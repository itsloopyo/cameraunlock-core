#!/usr/bin/env pwsh
#Requires -Version 5.1
# ============================================================================
# Tests for the "Make it the latest release" step of promote-mod.yml
# ============================================================================
# Run: pixi run test-powershell-promote-mod
#
# Takes the step's script out of the workflow and runs it in a throwaway mod
# repo with three releases, with a gh that answers from a list and records what
# it was asked to edit. Reaches no network. Needs git on PATH.
# ============================================================================

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$CoreRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Work = Join-Path ([IO.Path]::GetTempPath()) "promote-mod-$([guid]::NewGuid().ToString('N'))"

$script:Failures = 0
function Check {
    param([string]$Name, [bool]$Condition, [string]$Detail)
    if ($Condition) {
        Write-Host "PASS  $Name" -ForegroundColor Green
    } else {
        Write-Host "FAIL  $Name - $Detail" -ForegroundColor Red
        $script:Failures++
    }
}

function Invoke-Git {
    & git -c user.name=test -c user.email=test@example.invalid -c core.autocrlf=false -c advice.detachedHead=false @args
    if ($LASTEXITCODE -ne 0) { throw "git $($args -join ' ') failed" }
}

$lines = [IO.File]::ReadAllLines((Join-Path $CoreRoot '.github\workflows\promote-mod.yml'))
$at = [array]::IndexOf($lines, '      - name: Make it the latest release')
if ($at -lt 0) { throw 'promote-mod.yml has no step "Make it the latest release".' }
while ($lines[$at] -ne '        run: |') { $at++ }
$body = for ($i = $at + 1; $i -lt $lines.Count -and ($lines[$i] -eq '' -or $lines[$i].StartsWith(' ' * 10)); $i++) { $lines[$i] -replace '^ {10}', '' }
$step = @'
$ErrorActionPreference = 'Stop'
function gh {
    $global:LASTEXITCODE = 0
    if ($args[0] -eq 'api') { return Get-Content releases.jsonl }
    Add-Content edits.txt ($args -join ' ')
}
'@ + "`n" + ($body -join "`n")

function New-Release {
    param([string]$Tag, [bool]$Prerelease, [string[]]$Assets = @('Mod-installer.zip', 'cameraunlock-package.toml'))
    return [pscustomobject]@{ tag = $Tag; prerelease = $Prerelease; assets = $Assets }
}

function Invoke-Promotion {
    param([string]$Tag, [object[]]$Releases, [string]$Token = 'token')

    $root = Join-Path $Work ([guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path "$root\src", "$root\cameraunlock-core\scripts" -Force | Out-Null
    Copy-Item (Join-Path $CoreRoot 'scripts\generate-release-notes.ps1') "$root\cameraunlock-core\scripts"
    Copy-Item -Recurse (Join-Path $CoreRoot 'powershell') "$root\cameraunlock-core\powershell"
    $values = @{ TAG = $Tag; REPO = 'o/r'; ARTIFACT_PATHS = 'src/'; PROJECT_NAME = 'Mod'; CAMERAUNLOCK_CATALOG_TOKEN = $Token; GITHUB_OUTPUT = "$root\output.txt" }
    Push-Location $root
    try {
        Invoke-Git init -q -b main
        foreach ($version in '0.7.0', '0.7.1', '0.7.2') {
            Set-Content src\a.txt $version
            Invoke-Git add src
            Invoke-Git commit -q -m "fix: the fault of $version"
            Invoke-Git commit -q --allow-empty -m "Release v$version"
            Invoke-Git tag "v$version"
        }
        Invoke-Git checkout -q $Tag
        $Releases | ForEach-Object { $_ | ConvertTo-Json -Compress } | Set-Content releases.jsonl
        Set-Content step.ps1 $step
        foreach ($name in $values.Keys) { Set-Item "Env:$name" $values[$name] }
        $ErrorActionPreference = 'Continue'
        $said = (& (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File step.ps1 2>&1 | ForEach-Object { "$_" }) -join "`n"
        $exit = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        $read = { param($file) if (Test-Path $file) { ((Get-Content $file) -join "`n").Trim() } else { '' } }
        return [pscustomobject]@{ Exit = $exit; Said = $said; Edits = & $read 'edits.txt'; Notes = & $read 'release-notes.txt'; Output = (& $read 'output.txt') -replace "`0", '' }
    } finally {
        Pop-Location
        foreach ($name in $values.Keys) { Remove-Item "Env:$name" -ErrorAction Ignore }
    }
}

try {
    $r = Invoke-Promotion 'v0.7.2' @((New-Release 'dev' $true), (New-Release 'v0.7.2' $true), (New-Release 'v0.7.1' $true), (New-Release 'v0.7.0' $false))
    Check 'a pre-release becomes the latest release' ($r.Exit -eq 0 -and $r.Edits -eq 'release edit v0.7.2 --repo o/r --prerelease=false --latest --notes-file release-notes.txt') "$($r.Exit) [$($r.Edits)] $($r.Said)"
    Check 'its notes cover a version that was never promoted' ($r.Notes -match 'fault of 0\.7\.2' -and $r.Notes -match 'fault of 0\.7\.1') $r.Notes
    Check 'its notes stop at the release players have' ($r.Notes -and $r.Notes -notmatch 'fault of 0\.7\.0') $r.Notes
    Check 'a Headstart package goes on to the catalog' ($r.Output -match 'package=true') $r.Output

    $r = Invoke-Promotion 'v0.7.2' @((New-Release 'v0.7.2' $false), (New-Release 'v0.7.0' $false))
    Check 'run again for the version it promoted, it changes nothing and the steps after it still run' ($r.Exit -eq 0 -and -not $r.Edits -and $r.Output -match 'package=true') "$($r.Exit) [$($r.Edits)] $($r.Said)"

    $r = Invoke-Promotion 'v0.7.1' @((New-Release 'v0.7.1' $true @('Mod-installer.zip')), (New-Release 'v0.7.0' $false)) -Token ''
    Check 'a mod with no Headstart package needs no catalog token' ($r.Exit -eq 0 -and $r.Edits -and $r.Output -match 'package=false') "$($r.Exit) $($r.Said)"

    $refusals = @(
        @{ Why = 'a version older than the one players have'; Tag = 'v0.7.1'; Says = 'older than v0\.7\.2'; Releases = @((New-Release 'v0.7.2' $false), (New-Release 'v0.7.1' $true)) },
        @{ Why = 'a tag with no release'; Tag = 'v0.7.2'; Says = 'has no release v0\.7\.2'; Releases = @((New-Release 'v0.7.0' $false), (New-Release 'dev' $true)) },
        @{ Why = 'a branch'; Tag = 'main'; Says = "'main' is not vX\.Y\.Z"; Releases = @((New-Release 'v0.7.0' $false)) },
        @{ Why = 'a Headstart package without the catalog token'; Tag = 'v0.7.2'; Token = ''; Says = 'CAMERAUNLOCK_CATALOG_TOKEN is not set'; Releases = @((New-Release 'v0.7.2' $true)) }
    )
    foreach ($c in $refusals) {
        $r = Invoke-Promotion $c.Tag $c.Releases -Token $(if ($c.ContainsKey('Token')) { $c.Token } else { 'token' })
        Check "refuses $($c.Why)" ($r.Exit -eq 1 -and $r.Said -match $c.Says -and -not $r.Edits) "$($r.Exit) [$($r.Edits)] $($r.Said)"
    }
} finally {
    if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
}

if ($script:Failures -gt 0) {
    Write-Host "$script:Failures check(s) failed" -ForegroundColor Red
    exit 1
}
Write-Host 'All checks passed' -ForegroundColor Green
