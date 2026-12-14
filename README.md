# AutoSupports 0.1.0 (local build backup)

This repository stores the AutoSupports 0.1.0 C++ source code and an unchanged ZIP backup release of the locally installed Satisfactory mod found in `FactoryGame/Mods/AutoSupports`.

## Identified metadata

- Friendly name: Auto Supports
- Mod identifier/module: `AutoSupports`
- Version: `0.1.0`
- Author field: `Artem`
- Required SML version: `^3.12.0`
- Platform binaries included: Steam and Epic Games Store, Windows x64
- Archive: `AutoSupports-0.1.0-windows.zip`

## Source code

The C++ source is in `Mods/AutoSupports`:

- `AutoSupports.uplugin` — plugin metadata and SML dependency.
- `Source/AutoSupports` — module rules, public headers, and implementation files.

The project targets C++20 and Satisfactory Mod Loader `^3.12.0`. To build it, place `Mods/AutoSupports` in a compatible SatisfactoryModLoader project and use its configured Unreal Engine toolchain.

Generated `Binaries`, `Intermediate`, `Saved`, and `DerivedDataCache` directories are intentionally excluded from version control.

## Important distinction

This local build is **not the same package** as the public mod **Auto Supports** by Storm/Kyle Albert. The public mod uses the identifier `AutoSupport` (without the final `s`) and has a different version history and source repository.

## Installation

Extract the archive so that the resulting folder is:

`Satisfactory/FactoryGame/Mods/AutoSupports`

The archive is a backup of compiled binaries and packaged assets; it does not contain project source code.

## License and redistribution

No license file or redistribution grant was present in the installed local folder. Accordingly, this repository should remain private unless the copyright holder confirms the applicable license. See `DISTRIBUTION-NOTICE.md`.

## Integrity

SHA-256 checksums are recorded in `SHA256SUMS.txt`.
