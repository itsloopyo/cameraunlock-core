using System;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using CameraUnlock.Core.Data;

namespace CameraUnlock.Core.Protocol
{
    /// <summary>
    /// Receives OpenTrack UDP packets on port 4242.
    /// Thread-safe lock-free implementation using volatile reads.
    /// Optionally applies coordinate transformation at receive time.
    /// </summary>
    public sealed class OpenTrackReceiver : ITrackingDataSource, IDisposable
    {
        public const int DefaultPort = 4242;
        private const int ReceiveTimeoutMs = 100;
        private const int DisconnectThreshold = 50;
        private const int ErrorBackoffMs = 16;
        // Polled fast rather than lazily: the common case is a second game still
        // holding the port, and the user expects tracking to come alive as soon as
        // they close it. A failed bind is cheap, so the wait is sub-second.
        private const int RetryIntervalMs = 500;
        private const int RetryLogIntervalMs = 30000;
        private const int RetrySleepSliceMs = 100;

        /// <summary>
        /// Default max age in milliseconds for data to be considered fresh.
        /// </summary>
        public const int DefaultMaxDataAgeMs = 500;

        /// <summary>
        /// How long the source followed may go quiet before another sender takes over, as
        /// the C++ UdpReceiver's kSourceHandoverMs.
        /// </summary>
        public const int SourceHandoverMs = 2000;

#if NULLABLE_ENABLED
        private UdpClient? _udpClient;
        private Thread? _receiveThread;
#else
        private UdpClient _udpClient;
        private Thread _receiveThread;
#endif
        private volatile bool _isRunning;
        private volatile bool _isConnected;
        private int _consecutiveTimeouts;
        private SocketError _lastLoggedSocketError = SocketError.Success;
        private bool _disposed;

        // Port retry state
        private volatile bool _retrying;
#if NULLABLE_ENABLED
        private Thread? _retryThread;
#else
        private Thread _retryThread;
#endif
        private int _port;

        // Publication sequence for the pose/position/timestamp group. Each of those
        // fields is individually volatile, but the GROUP is not: a reader could observe
        // packet N's timestamp beside packet N-1's position, which the interpolator reads
        // as a new sample and latches one behind, then skips the real value because it
        // arrives on an unchanged timestamp. Odd means a write is in progress. Single
        // writer (the receive thread), so a reader only has to retry.
        private long _publishSeq;

        private volatile float _rotationPitch;
        private volatile float _rotationYaw;
        private volatile float _rotationRoll;
        private long _timestampTicks;
        private volatile bool _isRemoteConnection;
        private volatile bool _firstPacketLogged;

        // Position data (meters)
        private volatile float _positionX;
        private volatile float _positionY;
        private volatile float _positionZ;

        // Trailer counters are latched without centring; the tracker owns centring.
        // Receive thread only, as the gate is; Start() resets all three before the thread exists.
        private byte _lastRecenterCounter;
        private bool _hasRecenterCounter;
        private readonly PoseJumpGate _poseGate = new PoseJumpGate();
        private long _frozenPackets;

        // The sender followed, and when it last sent. Receive thread only; Start() resets them.
#if NULLABLE_ENABLED
        private IPEndPoint? _primarySource;
#else
        private IPEndPoint _primarySource;
#endif
        private long _primaryLastSeenTicks;
        private bool _secondSourceLogged;
        private int _recenterRequested;

        // Recenter offset
        private float _offsetYaw;
        private float _offsetPitch;
        private float _offsetRoll;
        private float _offsetX;
        private float _offsetY;
        private float _offsetZ;
        private readonly object _offsetLock = new object();

        // Serialises Stop() against RetryLoop publishing a newly-bound socket, so a retry
        // that succeeds concurrently with a shutdown cannot leave _isRunning set.
        private readonly object _lifecycleLock = new object();

        // Optional coordinate transformer
#if NULLABLE_ENABLED
        private readonly CoordinateTransformer? _transformer;
#else
        private readonly CoordinateTransformer _transformer;
#endif

        /// <summary>
        /// Creates a receiver with no coordinate transformation.
        /// </summary>
        public OpenTrackReceiver() : this(null)
        {
        }

        /// <summary>
        /// Creates a receiver with optional coordinate transformation.
        /// </summary>
        /// <param name="transformer">Optional transformer to apply to received data. Pass null for no transformation.</param>
#if NULLABLE_ENABLED
        public OpenTrackReceiver(CoordinateTransformer? transformer)
#else
        public OpenTrackReceiver(CoordinateTransformer transformer)
#endif
        {
            _transformer = transformer;
        }

        /// <summary>
        /// Whether the receiver has a coordinate transformer configured.
        /// </summary>
        public bool HasTransformer => _transformer != null;

        public bool IsReceiving => _isConnected;

        // The port the socket holds, which is the one the OS chose when Start was given 0.
        internal int BoundPort
        {
            get
            {
                var client = _udpClient;
                return client == null ? 0 : ((IPEndPoint)client.Client.LocalEndPoint).Port;
            }
        }

        public bool IsFailed { get; private set; }
        public bool IsRemoteConnection => _isRemoteConnection;

        /// <summary>
        /// Packets ignored because the tracker had stopped tracking and was repeating one
        /// pose, or held back for the packet after them to confirm (see
        /// <see cref="PoseJumpGate"/>). Counted since the last Start().
        /// </summary>
        public long FrozenPacketCount => Interlocked.Read(ref _frozenPackets);

        /// <summary>
        /// Classifies a packet source as remote or same-machine. Loopback is the whole
        /// 127.0.0.0/8 block, not just 127.0.0.1: pointing OpenTrack at 127.0.0.2 to keep
        /// several local streams apart is a real pattern.
        ///
        /// Must stay in agreement with cameraunlock::IsRemoteAddress on the C++ side. The
        /// two languages disagreeing means the same sender gets LocalSmoothing in one mod
        /// and RemoteSmoothing in another, with nothing to catch it.
        /// </summary>
        public static bool IsRemoteAddress(IPAddress address)
        {
            return !IPAddress.IsLoopback(address);
        }

        /// <summary>
        /// Optional logging callback for bind failures and retry messages.
        /// </summary>
#if NULLABLE_ENABLED
        public Action<string>? Log { get; set; }
#else
        public Action<string> Log { get; set; }
#endif

        public bool Start(int port = DefaultPort)
        {
            if (_disposed) return false;
            // Already-running is only success if it is running on the port asked for.
            // Reporting true for a different port left a mod that rebinds its UDP port
            // from config listening on the old one while believing the rebind took.
            //
            // IsFailed is deliberately NOT set here: the receiver is healthy, just bound
            // elsewhere, and a mod polling IsFailed as a health light should not see a
            // fault. The mismatch is reported through the return value and the log, so
            // call Stop() before Start() on a new port.
            if (_isRunning)
            {
                if (port != _port)
                {
                    Log?.Invoke(string.Format(
                        "Start({0}) ignored - already listening on port {1}. Stop() first to rebind.",
                        port, _port));
                }
                return port == _port;
            }
            if (_retrying) return false;
            IsFailed = false;
            _port = port;
            _isRemoteConnection = false;
            _firstPacketLogged = false;
            _hasRecenterCounter = false;
            _poseGate.Reset();
            _primarySource = null;
            _primaryLastSeenTicks = 0;
            _secondSourceLogged = false;
            Interlocked.Exchange(ref _frozenPackets, 0L);
            Interlocked.Exchange(ref _recenterRequested, 0);
            Interlocked.Exchange(ref _timestampTicks, 0L);

            UdpClient client;
            try
            {
                // IPv4 only. Binding dual-stack would deliver a same-machine IPv4 sender
                // as ::ffff:127.0.0.1, which IPAddress.IsLoopback does not recognise, so
                // every local user would be silently reclassified as remote and handed
                // RemoteSmoothing. Widen the classifier to unmap first if this ever changes.
                client = new UdpClient(new IPEndPoint(IPAddress.Any, port));
                // ReceiveLoop waits in Poll, but a socket Poll reports readable can still
                // have nothing to read (Linux select(2) drops a datagram that fails its
                // checksum at the read), and this keeps that read from blocking until Stop.
                client.Client.ReceiveTimeout = ReceiveTimeoutMs;
            }
            catch (SocketException ex)
            {
                IsFailed = true;
                // Only AddressAlreadyInUse means another process holds the port. A
                // port inside a Windows excluded range (Hyper-V, WSL and Docker
                // reserve them) fails with AccessDenied 10013, and an address the
                // host does not own fails with AddressNotAvailable 10049 - naming
                // either of those as a running game sends the player hunting a
                // process that does not exist, so the hint is gated on the code the
                // socket actually returned.
                Log?.Invoke(string.Format(
                    "UDP port {0} bind failed: {1} ({2}) - {3}.{4} Retrying every {5}ms and will start listening as soon as the bind succeeds.",
                    port, ex.SocketErrorCode, ex.ErrorCode, ex.Message.TrimEnd('.'),
                    ex.SocketErrorCode == SocketError.AddressAlreadyInUse
                        ? " Another program holds the port - another game still running?"
                        : string.Empty,
                    RetryIntervalMs));
                StartRetryLoop();
                return false;
            }

            // Published under the same lock RetryLoop uses, for the same reason: a Stop()
            // landing between the socket assignment and the _isRunning write would close
            // the socket and then see no thread to join, leaving _isRunning true with no
            // receiver - and every later Start() short-circuits on "already running" while
            // tracking is dead. The bind stays outside the lock so a blocking failure
            // path cannot hold it.
            lock (_lifecycleLock)
            {
                _udpClient = client;
                _isRunning = true;
                _receiveThread = new Thread(ReceiveLoop)
                {
                    Name = "CameraUnlock-OpenTrackReceiver",
                    IsBackground = true
                };
                _receiveThread.Start();
            }
            return true;
        }

        private void StartRetryLoop()
        {
            _retrying = true;
            _retryThread = new Thread(RetryLoop)
            {
                Name = "CameraUnlock-PortRetry",
                IsBackground = true
            };
            _retryThread.Start();
        }

        private void RetryLoop()
        {
            int attemptsPerLog = RetryLogIntervalMs / RetryIntervalMs;
            int attempts = 0;

            while (_retrying && !_disposed)
            {
                // Sleep in short increments so Stop()/Dispose() can interrupt quickly
                for (int i = 0; i < RetryIntervalMs / RetrySleepSliceMs; i++)
                {
                    if (!_retrying || _disposed) return;
                    Thread.Sleep(RetrySleepSliceMs);
                }
                if (!_retrying || _disposed) return;

                attempts++;

                try
                {
                    var client = new UdpClient(new IPEndPoint(IPAddress.Any, _port));
                    client.Client.ReceiveTimeout = ReceiveTimeoutMs;

                    if (!_retrying || _disposed)
                    {
                        try { client.Close(); }
                        catch (SocketException) { }
                        return;
                    }

                    // Stop() can land between the check above and publication here. It
                    // clears _isRunning and joins whatever _receiveThread it can see, so a
                    // receiver published afterwards survives with _isRunning true: the next
                    // Start() then short-circuits on "already running" and tracking is dead
                    // for the process lifetime with IsFailed clear. Publish under the lock
                    // Stop() takes, and unwind if it already ran.
                    lock (_lifecycleLock)
                    {
                        if (!_retrying || _disposed)
                        {
                            try { client.Close(); }
                            catch (SocketException) { }
                            return;
                        }

                        _udpClient = client;
                        IsFailed = false;
                        _retrying = false;

                        _isRunning = true;
                        _receiveThread = new Thread(ReceiveLoop)
                        {
                            Name = "CameraUnlock-OpenTrackReceiver",
                            IsBackground = true
                        };
                        _receiveThread.Start();
                    }

                    Log?.Invoke(string.Format("UDP port {0} bind succeeded - now listening (waited {1}s)", _port, attempts * RetryIntervalMs / 1000));
                    return;
                }
                catch (SocketException ex)
                {
                    // Names the error this attempt got, not the one the first bind
                    // reported: a port can go from AddressAlreadyInUse to AccessDenied
                    // when a reservation lands on it, and repeating the original cause
                    // would hide that the fix has changed.
                    if (attempts % attemptsPerLog == 0)
                    {
                        Log?.Invoke(string.Format("Still waiting for UDP port {0}: {1} ({2}s elapsed)",
                            _port, ex.SocketErrorCode, attempts * RetryIntervalMs / 1000));
                    }
                }
            }
        }

        public void Stop()
        {
            // Only the flag writes are serialised against RetryLoop's publication. The
            // joins below must stay outside the lock: RetryLoop takes it, and joining a
            // thread that is blocked on a lock this one holds is a deadlock.
            lock (_lifecycleLock)
            {
                _isRunning = false;
                _retrying = false;
            }

            var retryThread = _retryThread;
            _retryThread = null;
            if (retryThread != null)
                retryThread.Join(1000);

            var thread = _receiveThread;
            _receiveThread = null;
            if (thread != null)
                thread.Join(1000);

            var client = _udpClient;
            _udpClient = null;
            if (client != null)
            {
                try { client.Close(); }
                catch (SocketException) { }
            }

            _isConnected = false;
            // Locality belongs to the connection that is ending. Left set, the next
            // session reports the previous sender's locality until its first packet.
            _isRemoteConnection = false;
            _firstPacketLogged = false;
            // Freshness is derived purely from this timestamp, so leaving the dead
            // session's value makes IsDataFresh() report true on a closed socket. A
            // stop/start toggle inside the freshness window then runs the whole
            // per-frame pipeline against no stream.
            Interlocked.Exchange(ref _timestampTicks, 0L);
        }

        /// <summary>
        /// Gets raw pose with timestamp, without any offset applied.
        /// </summary>
        public TrackingPose GetRawPose()
        {
            float yaw, pitch, roll, px, py, pz;
            long timestamp;
            ReadSnapshot(out yaw, out pitch, out roll, out px, out py, out pz, out timestamp);
            return new TrackingPose(yaw, pitch, roll, timestamp);
        }

        /// <summary>
        /// Gets raw rotation values without offset or transformation applied.
        /// </summary>
        public void GetRawRotation(out float yaw, out float pitch, out float roll)
        {
            float px, py, pz;
            long timestamp;
            ReadSnapshot(out yaw, out pitch, out roll, out px, out py, out pz, out timestamp);
        }

        // Reads the pose/position/timestamp group as one consistent snapshot. Retries
        // while the writer is mid-publication (odd sequence) or if the sequence moved
        // during the read. Bounded: the writer holds the window for six float stores, so
        // this converges immediately in practice, and exhausting the budget just returns
        // the fields as read - exactly the behaviour before the seqlock existed, never
        // worse. Spinning unbounded on the render thread would be the bigger hazard.
        private void ReadSnapshot(out float yaw, out float pitch, out float roll,
                                  out float px, out float py, out float pz,
                                  out long timestamp)
        {
            const int MaxSpins = 64;
            for (int spin = 0; ; spin++)
            {
                long before = Interlocked.Read(ref _publishSeq);

                yaw = _rotationYaw;
                pitch = _rotationPitch;
                roll = _rotationRoll;
                px = _positionX;
                py = _positionY;
                pz = _positionZ;
                timestamp = Interlocked.Read(ref _timestampTicks);

                long after = Interlocked.Read(ref _publishSeq);
                if (before == after && (before & 1L) == 0L) return;
                if (spin >= MaxSpins) return;
            }
        }

        /// <summary>
        /// Gets the latest pose with the recenter offset applied, and the configured
        /// coordinate transformation if the receiver was constructed with one.
        /// </summary>
        public TrackingPose GetLatestPose()
        {
            float yaw, pitch, roll, px, py, pz;
            long timestamp;
            ReadSnapshot(out yaw, out pitch, out roll, out px, out py, out pz, out timestamp);

            // Use explicit Monitor calls for old Mono compatibility
            Monitor.Enter(_offsetLock);
            try
            {
                yaw -= _offsetYaw;
                pitch -= _offsetPitch;
                roll -= _offsetRoll;
            }
            finally
            {
                Monitor.Exit(_offsetLock);
            }

            var pose = new TrackingPose(yaw, pitch, roll, timestamp);

            // Applied HERE, not only in GetLatestPoseTransformed. The transformer is a
            // constructor argument and the class doc has always said it is applied at
            // receive time, but nothing in the shipped pipeline called the Transformed
            // variant - it is not on ITrackingDataSource, and HeadTrackingSession,
            // StaticHeadTrackingCore, RemoteRecenter and ViewMatrixTrackingController all
            // call this one. A mod that passed a transformer got HasTransformer == true,
            // a camera yawing the wrong way, and no error.
            if (_transformer != null)
            {
                pose = _transformer.Transform(pose);
            }

            return pose;
        }

        /// <summary>
        /// Identical to <see cref="GetLatestPose"/>, which now applies the transformer
        /// itself. Retained so existing callers keep compiling.
        /// </summary>
        [Obsolete("GetLatestPose() now applies the coordinate transformer. Call that instead.")]
        public TrackingPose GetLatestPoseTransformed()
        {
            return GetLatestPose();
        }

        /// <summary>
        /// Gets the latest position with recenter offset applied.
        /// </summary>
        public PositionData GetLatestPosition()
        {
            float ry, rp, rr, x, y, z;
            long timestamp;
            ReadSnapshot(out ry, out rp, out rr, out x, out y, out z, out timestamp);

            Monitor.Enter(_offsetLock);
            try
            {
                x -= _offsetX;
                y -= _offsetY;
                z -= _offsetZ;
            }
            finally
            {
                Monitor.Exit(_offsetLock);
            }

            return new PositionData(x, y, z, timestamp);
        }

        /// <summary>
        /// Checks if the latest data is fresh (received within maxAgeMs milliseconds).
        /// More reliable than IsReceiving for detecting stale data.
        /// </summary>
        /// <param name="maxAgeMs">Maximum age in milliseconds (default 500).</param>
        /// <returns>True if data was received recently.</returns>
        public bool IsDataFresh(int maxAgeMs = DefaultMaxDataAgeMs)
        {
            long timestamp = Interlocked.Read(ref _timestampTicks);
            if (timestamp == 0) return false;

            long elapsed = Stopwatch.GetTimestamp() - timestamp;
            double elapsedMs = elapsed * 1000.0 / Stopwatch.Frequency;
            return elapsedMs < maxAgeMs;
        }

        public void Recenter()
        {
            // Through the snapshot, NOT six independent volatile loads. This is the one
            // caller where a torn rotation/position pair becomes a PERSISTENT offset
            // rather than a one-frame glitch: capture packet N's rotation beside packet
            // N-1's position and the mismatch is baked into the centre until the next
            // recenter.
            float yaw, pitch, roll, px, py, pz;
            long timestamp;
            ReadSnapshot(out yaw, out pitch, out roll, out px, out py, out pz, out timestamp);

            // Use explicit Monitor calls for old Mono compatibility
            Monitor.Enter(_offsetLock);
            try
            {
                _offsetYaw = yaw;
                _offsetPitch = pitch;
                _offsetRoll = roll;
                _offsetX = px;
                _offsetY = py;
                _offsetZ = pz;
            }
            finally
            {
                Monitor.Exit(_offsetLock);
            }
        }

        /// <summary>
        /// Always false. The HCAM trailer is still parsed, but it no longer raises a
        /// recenter request: Headcam zeroes its own output on CENTER and the pipeline's
        /// centre is identity, so the zeroed stream is already correct. Kept on the API
        /// because mods call it; they simply never see a press.
        /// </summary>
        public bool TryConsumeRecenterRequest()
        {
            return Interlocked.Exchange(ref _recenterRequested, 0) == 1;
        }

        /// <summary>
        /// Resets the recenter offset to zero.
        /// </summary>
        public void ResetOffset()
        {
            // Use explicit Monitor calls for old Mono compatibility
            Monitor.Enter(_offsetLock);
            try
            {
                _offsetYaw = 0;
                _offsetPitch = 0;
                _offsetRoll = 0;
                _offsetX = 0;
                _offsetY = 0;
                _offsetZ = 0;
            }
            finally
            {
                Monitor.Exit(_offsetLock);
            }
        }

        private void ReceiveLoop()
        {
            EndPoint remoteEndpoint = new IPEndPoint(IPAddress.Any, 0);
            // UdpClient.Receive's own buffer size, so no datagram is cut short.
            var data = new byte[0x10000];

            while (_isRunning)
            {
                try
                {
                    // Snapshot the field: Stop() nulls it, and re-reading it for the
                    // Receive call would dereference null on the receive thread - an
                    // unhandled background-thread exception, which kills the process on
                    // .NET Framework rather than just ending tracking.
                    var client = _udpClient;
                    if (client == null) break;
                    // Snapshotted for the same reason: closing the UdpClient nulls Client.
                    var socket = client.Client;
                    if (socket == null) break;

                    // The wait is a Poll, which takes nothing off the socket. Waiting in
                    // ReceiveFrom on the socket's receive timeout loses the datagram that
                    // arrives as the timeout runs out: on Windows 53 of 400 packets sent
                    // within 1.5 ms of that moment never reached the caller, and none of
                    // 400 did with the Poll.
                    if (!socket.Poll(ReceiveTimeoutMs * 1000, SelectMode.SelectRead))
                    {
                        CountSilentWait();
                        continue;
                    }

                    int received = socket.ReceiveFrom(data, ref remoteEndpoint);

                    // Traffic that publishes nothing (short, unparseable, gated, or from a
                    // sender other than the locked one) never leaves a wait empty, so
                    // the silent-wait count alone kept IsReceiving true on the last pose for
                    // as long as anyone on the LAN kept sending.
                    DisconnectIfSilent();

                    if (received >= OpenTrackPacket.MinPacketSize)
                    {
                        // ALL-OR-NOTHING, matching the C++ ports' TryParseAll: a datagram
                        // counts only if BOTH the angles and the position are finite.
                        // Validating them independently meant a packet with good angles and
                        // a non-finite x published a NEW timestamp beside the PREVIOUS
                        // packet's position - which is exactly the stale pairing the
                        // sequence bracket below exists to prevent, arriving through the
                        // front door. Every 48-byte packet carries all six doubles, so this
                        // rejects nothing a well-behaved tracker sends.
                        bool anglesValid = OpenTrackPacket.TryParse(data, out TrackingPose parsed);
                        bool positionValid = OpenTrackPacket.TryParsePosition(data, out PositionData positionParsed);
                        bool poseValid = anglesValid && positionValid;

                        // Lock onto the first tracker that sends and ignore any other until it
                        // has been silent for SourceHandoverMs, as the C++ receiver does. Two
                        // apps sending to the port made the pose alternate between them
                        // packet by packet, and the view flick between two positions. After
                        // the parse, so garbage from another host cannot take the lock.
                        if (poseValid && !FollowsSource((IPEndPoint)remoteEndpoint)) continue;

                        // The trailer is read BEFORE the gate below. It no longer raises a
                        // recenter request: Headcam owns centring, zeroing its own output
                        // on CENTER, and the pipeline's centre is identity. But a press is
                        // exactly the shape the gate exists to reject, a long jump to the
                        // app's new neutral that then sits still, and the trailer is the
                        // tracker saying the jump is deliberate. A new counter, or the
                        // first one of a stream, is a press.
                        bool pressed = false;
                        // The parser tests the array's length, not the datagram's, and past this
                        // datagram's end the buffer holds an earlier one's bytes.
                        if (poseValid && received >= OpenTrackPacket.PacketSizeWithTrailer &&
                            OpenTrackPacket.TryParseRecenterCounter(data, out byte recenterCounter))
                        {
                            pressed = !_hasRecenterCounter || recenterCounter != _lastRecenterCounter;
                            _lastRecenterCounter = recenterCounter;
                            _hasRecenterCounter = true;
                        }

                        if (poseValid)
                        {
                            if (pressed)
                            {
                                _poseGate.Announce(parsed.Yaw, parsed.Pitch, parsed.Roll);
                            }
                            else if (!_poseGate.Accept(parsed.Yaw, parsed.Pitch, parsed.Roll))
                            {
                                // Nothing of a refused packet is published, its arrival time
                                // included, so IsDataFresh goes false on a tracker that has
                                // lost the head as it does on one that has gone silent.
                                Interlocked.Increment(ref _frozenPackets);
                                continue;
                            }

                            // Odd for the duration of the write; readers spin past it.
                            Interlocked.Increment(ref _publishSeq);

                            _rotationYaw = parsed.Yaw;
                            _rotationPitch = parsed.Pitch;
                            _rotationRoll = parsed.Roll;

                            // Classify only packets that survived validation. A malformed
                            // datagram is discarded, so letting it set the flag would let
                            // any LAN host flip a local user onto RemoteSmoothing by
                            // sending 48 bytes of garbage at the port.
                            //
                            _isRemoteConnection = IsRemoteAddress(((IPEndPoint)remoteEndpoint).Address);

                            // Latched once per session. Without it a mod's log shows the
                            // port bound and then nothing, so "no head tracking" cannot be
                            // split into "the tracker never sent" and "it sent and the
                            // camera path dropped it" without asking the player to test
                            // again. Placed after validation so a garbage datagram cannot
                            // claim the tracker arrived.
                            if (!_firstPacketLogged)
                            {
                                _firstPacketLogged = true;
                                Log?.Invoke(string.Format(
                                    "First tracker packet accepted from {0} ({1} source)",
                                    remoteEndpoint,
                                    _isRemoteConnection ? "remote" : "local"));
                            }

                            _positionX = positionParsed.X;
                            _positionY = positionParsed.Y;
                            _positionZ = positionParsed.Z;

                            // Published last of the pose data, and with a full fence, so a
                            // reader that observes this timestamp is guaranteed to see the
                            // rotation AND position that came with it. Publishing it right
                            // after the rotation let GetLatestPosition pair a new timestamp
                            // with the previous packet's position, which the interpolator
                            // reads as a new sample and latches one sample behind.
                            //
                            // A frame tells a new pose by this timestamp moving, so two poses
                            // never share one: two datagrams queued back to back can be taken
                            // in one tick, and the second would read as the first again.
                            long publishedTicks = Stopwatch.GetTimestamp();
                            long previousTicks = Interlocked.Read(ref _timestampTicks);
                            if (publishedTicks <= previousTicks) publishedTicks = previousTicks + 1;
                            Interlocked.Exchange(ref _timestampTicks, publishedTicks);

                            // Back to even: the group is now consistent.
                            Interlocked.Increment(ref _publishSeq);

                            // Same-connection liveness, for validated traffic only. Set for
                            // any 48-byte datagram, a LAN host streaming garbage would hold
                            // IsReceiving true and pin _consecutiveTimeouts at 0 forever,
                            // so the tracker-restart re-arm below could never fire.
                            _isConnected = true;
                            _consecutiveTimeouts = 0;
                        }
                    }
                }
                catch (SocketException ex)
                {
                    if (ex.SocketErrorCode == SocketError.TimedOut)
                    {
                        CountSilentWait();
                    }
                    else if (ex.SocketErrorCode == SocketError.Interrupted)
                    {
                        break;
                    }
                    else
                    {
                        // Everything else used to be swallowed with no log, no disconnect
                        // accounting and no backoff - so an unexpected socket error stopped
                        // all tracking while IsReceiving kept reporting healthy. Logged
                        // once per distinct code, and counted, so IsReceiving degrades
                        // honestly.
                        if (ex.SocketErrorCode != _lastLoggedSocketError)
                        {
                            _lastLoggedSocketError = ex.SocketErrorCode;
                            Log?.Invoke(string.Format(
                                "UDP receive error {0} ({1}) - tracking may stall",
                                ex.SocketErrorCode, ex.ErrorCode));
                        }
                        _consecutiveTimeouts++;
                        if (_consecutiveTimeouts >= DisconnectThreshold)
                        {
                            _isConnected = false;
                        }
                        // A socket that fails every call would otherwise spin a core until Stop().
                        Thread.Sleep(ErrorBackoffMs);
                    }
                }
                catch (ObjectDisposedException)
                {
                    break;
                }
            }
        }

        private void CountSilentWait()
        {
            _consecutiveTimeouts++;
            if (_consecutiveTimeouts >= DisconnectThreshold)
            {
                _isConnected = false;
                // A tracker app that restarts counts its presses from zero
                // again, so a counter latched from the old session would hide
                // the first press of the new one from the gate.
                _hasRecenterCounter = false;
            }
        }

        private void DisconnectIfSilent()
        {
            if (!_isConnected) return;
            long silenceTicks = Stopwatch.Frequency * ReceiveTimeoutMs * DisconnectThreshold / 1000;
            if (Stopwatch.GetTimestamp() - Interlocked.Read(ref _timestampTicks) < silenceTicks) return;
            _isConnected = false;
            _hasRecenterCounter = false;
        }

        private bool FollowsSource(IPEndPoint sender)
        {
            long now = Stopwatch.GetTimestamp();
            if (_primarySource != null && !(_primarySource.Address.Equals(sender.Address) && _primarySource.Port == sender.Port))
            {
                if ((now - _primaryLastSeenTicks) * 1000 / Stopwatch.Frequency < SourceHandoverMs)
                {
                    if (!_secondSourceLogged)
                    {
                        _secondSourceLogged = true;
                        Log?.Invoke(string.Format(
                            "a SECOND tracker source is sending to this port ({0}) - IGNORING it; the view is driven by {1}."
                            + " Two sources make the head pose alternate between them. Close whichever tracker you are not using.",
                            sender, _primarySource));
                    }
                    return false;
                }
                Log?.Invoke(string.Format("tracker source went silent; switching to {0}", sender));
            }
            _primarySource = new IPEndPoint(sender.Address, sender.Port);
            _primaryLastSeenTicks = now;
            return true;
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            Stop();
        }
    }
}
