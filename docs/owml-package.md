# OWML packages in Lopari

Outer Wilds uses `delivery_mode: "external"`: OWMM installs and maintains OWML. A package opts into
deployment by Lopari with `external.owml_mod_id: "itsloopyo.OuterWildsHeadTracking"` and
`strategy: "OWML"`. An external package without that field keeps its existing manager-only route.

Lopari reads `owmlPath` from OWMM's settings and checks the game directory OWML is configured for
against the selected installation. For this package, `mod_home` is the mod's folder under that OWML
installation's `Mods` directory. An existing install of the mod is found by its OWML `uniqueName`.
If there is none, a new folder uses that ID. Package metadata never gives an absolute deployment
path.

The four `files` entries use `anchor: "mod_home"` and target `OuterWildsHeadTracking.dll`,
`CameraUnlock.Core.dll`, `manifest.json` and `default-config.json`. This route does not accept
loader provisioning, variants, patches, runtime requirements or dependencies. `config.json` belongs
to the player, and deployment, repair and removal leave it out. If the mod is disabled, Play enables
it by changing only its `enabled` setting.

Lopari records the deployed files in its normal receipt. At launch it checks the files it owns and
repairs them from the catalog package if needed. A copy installed by OWMM can launch without a
Lopari receipt. A mod that is not installed needs a downloadable catalog package, or an install
through OWMM. For local development, Lopari's `pixi run go-local` can supply the rebuilt installer
ZIP.

The package validator checks the payload of an opted-in package and refuses missing sources. Older
Lopari builds do not support this opt-in. OWMM can still use the ZIP.
