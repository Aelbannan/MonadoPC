<div align="center">

# Replica Monado

**Native port of *Xenoblade Chronicles* (Wii)**

[![Status](https://img.shields.io/badge/status-early%20development-orange)]()
[![License](https://img.shields.io/badge/license-CC0%201.0-lightgrey)](LICENSE)

</div>

> [!IMPORTANT]
> This repository does **not** contain any copyrighted game assets, retail binaries, or disc data. A legally obtained copy of *Xenoblade Chronicles* (Wii) will be required to supply game assets.

---

## Overview

**Replica Monado** is a native port effort for *Xenoblade Chronicles* (Wii), seeded from a 100% matched C/C++ decompilation of the retail Wii executable (`main.dol`).

All Wii byte-matching, MWCC compiler, and decompilation harness tooling has been removed so this repository can focus cleanly on:

- Modern PC compiler portability (64-bit / endianness / C++ compatibility)
- Native build system setup
- Replacing Wii hardware & SDK layers (GX graphics, AX/CriWare audio, DVD filesystem, WPAD/KPAD input, OS threading, NAND saves) with cross-platform PC backends

---

## Status

**Early development.** The repository currently contains the clean decompiled C/C++ source snapshot (`src/`, `include/`, `libs/`) prior to PC build system and platform-layer bring-up.

---

## Codebase layout

| Directory | Subsystem | Role |
|-----------|-----------|------|
| [`src/kyoshin/`](src/kyoshin/) | `kyoshin` | Core game logic — battle, fields, menus, quests, camera, AI, events |
| [`include/`](include/) | `include` | Shared types, macros, compatibility definitions, and game headers |
| [`libs/monolib/`](libs/monolib/) | `monolib` | Monolith Soft engine — scene graph, views, tasks, math, resource management |
| [`libs/nw4r/`](libs/nw4r/) | `nw4r` | NintendoWare for Revolution (`g3d`, `lyt`, `snd`, `ut`, `math`, `db`) |
| [`libs/CriWare/`](libs/CriWare/) | `CriWare` | CRI Middleware (ADX/ADXF audio and filesystem streaming) |
| [`libs/RVL_SDK/`](libs/RVL_SDK/) | `RVL_SDK` | Nintendo Wii Revolution SDK (GX, OS, DVD, AX, WPAD, KPAD, NAND, etc.) — target for PC platform shims |
| [`libs/PowerPC_EABI_Support/`](libs/PowerPC_EABI_Support/) | `PowerPC_EABI_Support` | Metrowerks MSL C/C++ runtime and PowerPC EABI helpers — to be replaced by standard PC C/C++ runtime |
| [`libs/NdevExi2A/`](libs/NdevExi2A/) | `NdevExi2A` | Wii devkit EXI2A communication library |

---

## Credits

This project is built on top of the *Xenoblade Chronicles* (Wii) decompilation work:

- **[Aelbannan/xenoblade](https://github.com/Aelbannan/xenoblade)** — the 100% matched decompilation fork from which this codebase was seeded (`80b6c12`).
- **[xbret/xenoblade](https://github.com/xbret/xenoblade)** — the upstream *Xenoblade Chronicles* decompilation project and all of its contributors, whose foundational reverse engineering, headers, and matching work made this possible.

---

## License

This repository is dedicated to the public domain under [CC0 1.0 Universal](LICENSE).
