# Third-Party Notices and Development Sources

GTA Native Subs is licensed under the GNU General Public License,
version 3 or (at your option) any later version. See `LICENSE`.

This project is independent and is not affiliated with, sponsored by, or
endorsed by Rockstar Games, Take-Two Interactive, the GTA 6 development team,
or the maintainers of the compatibility layers and subtitle projects listed
below.

## Development Sources and Runtime Ecosystem

- **Clancy / clancy-larp**  
  <https://github.com/ka1qux/clancy-larp>  
  GPL-3.0-or-later. Reference for the native `mods` layout, title image
  discovery, and Xbox Series title behavior. Clancy's own `NOTICE` lists the
  upstream compatibility projects it carries, including VIctory, LARP, VODKA,
  XeSS, and others.

- **VODKA**  
  <https://github.com/skuza-oss/vodka>  
  GPL-3.0-or-later. Runtime host compatibility target, native `mods` folder
  behavior, and `larp-image-*` title module naming used by the speech hook.

- **VIctory**  
  <https://github.com/Marvisak/VIctory>  
  GPL-3.0-or-later. Compatibility-layer work credited by Clancy and VODKA.

- **LARP / LarpCity**  
  <https://github.com/larpcity/larp>  
  <https://github.com/gamingwithhomie/larp>  
  GPL-3.0-or-later. Compatibility-layer design and title-image conventions
  credited by Clancy and VODKA.

- **GTA6Subtitles (AIGitSubs)**  
  <https://github.com/Eerrly/GTA6Subtitles>  
  GameSub / VASR resource manifest formats, compact subtitle workflow, and
  the installed subtitle ecosystem this mod interoperates with. No source
  code, binaries, subtitle databases, fingerprints, or game data from
  GTA6Subtitles are bundled in this repository.

- **Veyra-LocalizationPlus**  
  <https://github.com/liusihang/Veyra-LocalizationPlus>  
  External Radio, Music, NPC, and Police subtitle/fingerprint databases.
  Users obtain these packages separately from the upstream release pages.
  No subtitle or fingerprint data is redistributed here.

- **Veyra-NRVideo / GameSub resource package**
  <https://github.com/Likely7/Veyra-NRVideo/releases>
  External GameSub resource package used for Radio, Music, NPC, and Police
  subtitle libraries. Users obtain compatible versions separately from the
  upstream release page. No package files, subtitle databases,
  fingerprints, or game data are redistributed here.

- **audfprint**  
  <https://github.com/dpwe/audfprint>  
  Landmark-based audio fingerprinting reference cited by GTA6Subtitles. The
  native matcher in this repository is an independent C++ implementation.

- **GtaSub**  
  <https://github.com/k1447266100-alt/GtaSub>  
  Windows engine integration reference cited by GTA6Subtitles.

- **Microsoft ApplicationLoopback sample**  
  <https://github.com/microsoft/Windows-classic-samples>  
  MIT License. Reference for WASAPI process-loopback activation APIs.

- **Apple Design Skill**  
  <https://github.com/dickwu/apple-design-skill>  
  MIT License. Design guidance consulted for the settings UI refactor. No
  code, CSS, or assets from that repository are bundled.

- **ViceSub**  
  <https://github.com/KeJunMao/ViceSub>  
  GPL-3.0. Research reference for native GTA VI speech/audio wave resource
  structure, active wave pool/cursor layout, and speech-bank decoding on the
  Xbox 1.0.2.1 build. No ViceSub binaries, subtitle catalogs, or game data
  are redistributed here.

- **OPPO Sans 3.0**
  <https://www.coloros.com/article/A00000050/>
  Copyright OPPO. Used as an optional subtitle font when the user downloads
  it directly from OPPO. The TTF files are not committed to this repository
  and are not included in release archives. `tools/fetch_oppo_sans.py`
  downloads the official package on the user's machine and extracts only
  `OPPOSans-Regular.ttf`, `OPPOSans-Medium.ttf`, and `OPPOSans-Bold.ttf`.
  Users must follow OPPO's font license and obtain the files from OPPO.

## Bundled Third-Party Components

- **MinHook** — Copyright (C) 2009-2017 Tsuda Kageyu.  
  BSD 2-Clause License. See `third_party/minhook/LICENSE.txt`.

- **miniz** — Copyright (C) 2013-2014 RAD Game Tools and Valve Software,
  Copyright (C) 2010-2014 Rich Geldreich and Tenacious Software LLC.  
  MIT License. See `third_party/miniz/LICENSE`.

- **nlohmann/json** — Copyright (C) 2013-2023 Niels Lohmann.  
  MIT License. See `third_party/nlohmann/LICENSE.MIT`.

## Platform Components

The build uses Windows SDK system components including `winsqlite3`, Windows
COM/WASAPI, DirectWrite-free GDI+, User32, and standard Windows libraries.
These components are supplied by the operating system and SDK, not bundled by
this repository.

## Not Bundled

This repository and its release archives do not contain:

- GTA 6 game executables, assets, audio, scripts, saves, or localization data;
- Clancy, VODKA, VIctory, LARP, GameSub, or Python runtimes;
- LocalizationPlus subtitle databases, compact postings, or fingerprint data;
- OPPO Sans TTF files or other redistributed font binaries;
- any generated event map, generated wave map, or player-specific
  configuration.

Users must supply their own legally obtained game files, compatibility-layer
installation, and subtitle packages, and follow the respective licenses and
terms of those projects.

## GPL Compliance

When distributing compiled binaries, distribute the corresponding source for
the same build and include the GPL license text. Third-party components
remain under their respective licenses. Source releases are available from
the repository's tagged GitHub releases.
