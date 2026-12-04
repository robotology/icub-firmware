# Quick start: build and use the host tools of embot::prot::can

This note tells how to build, on Windows and on Linux, the host programs that live in
`emBODY/eBcode/arch-arm/embot/prot/can/test`:

- `canpayloadof`: it forms / decodes the payload of an iCub CAN message (see `canpayloadof/README.md`),
- `roundtrip`: the test of the Sender / Receiver API,
- `compat`: the test of the legacy API.

You need two repositories side by side, for instance:

    <root>/icub-firmware          (or icub-firmware-devel, or your fork)
    <root>/icub-firmware-shared   (it holds embot/core)

If `icub-firmware-shared` is beside `icub-firmware` with exactly that name, CMake finds it by itself.
Otherwise give its folder with `-DICUB_FWSH=<folder>` (always with forward slashes `/`).


## 1. Windows (MSYS2 / MinGW-w64, no Visual Studio)

### 1.1 Install the tools (once)

1. Install MSYS2 from PowerShell (default folder `C:\msys64`):

       winget install MSYS2.MSYS2

2. Open **"MSYS2 UCRT64"** from the Start menu (not "MSYS2 MSYS") and install gcc, cmake, ninja and make:

       pacman -Syu
       pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-make

   If `pacman -Syu` closes the terminal, open it again and run the second command.
   Errors such as "Operation too slow" from one mirror are harmless if pacman ends with all packages installed.

3. Add `C:\msys64\ucrt64\bin` to the user PATH, from PowerShell:

       [Environment]::SetEnvironmentVariable("Path", [Environment]::GetEnvironmentVariable("Path","User") + ";C:\msys64\ucrt64\bin", "User")

4. Open a **new** PowerShell and check:

       g++ --version            # g++.exe (Rev..., Built by MSYS2 project) ...
       where.exe cmake          # C:\msys64\ucrt64\bin\cmake.exe
       where.exe ninja          # C:\msys64\ucrt64\bin\ninja.exe

   Note: in PowerShell `where` is an alias of `Where-Object` and prints nothing: use `where.exe`.

### 1.2 Build

From PowerShell:

    cd <root>\icub-firmware\emBODY\eBcode\arch-arm\embot\prot\can\test
    cmake -S . -B build -G Ninja -DICUB_FWSH=C:/<root>/icub-firmware-shared -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build

Expected: `cmake --build` ends without `FAILED`, `ctest` says `100% tests passed`.

On Windows the sanitizers are disabled (MinGW does not have them) and `canpayloadof.exe` is linked statically,
so it runs also outside MSYS2.

### 1.3 Use

In PowerShell a program in the current folder needs `.\` in front:

    .\build\canpayloadof.exe
    .\build\canpayloadof.exe --cmd SET_CURRENT_PID
    .\build\canpayloadof.exe --cmd SET_CURRENT_PID --kp 1.2 --ki 0.2 --kd 0
    .\build\canpayloadof.exe --decode "65 26 00 06 00 00 00 05"

To call it from any folder, copy it into a folder of the PATH:

    Copy-Item .\build\canpayloadof.exe C:\msys64\ucrt64\bin\
    canpayloadof --cmd SET_VELOCITY_PID


## 2. Linux (and WSL)

### 2.1 Install the tools (once)

Ubuntu / Debian:

    sudo apt install g++ cmake ninja-build

Any gcc or clang w/ C++17 and CMake >= 3.16 is fine.

### 2.2 Build

    cd <root>/icub-firmware/emBODY/eBcode/arch-arm/embot/prot/can/test
    cmake -S . -B build -G Ninja -DICUB_FWSH=<root>/icub-firmware-shared -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build

On Linux the address and undefined behaviour sanitizers are enabled by default.
To disable them: `-DEMBOT_SANITIZE=OFF`.

### 2.3 Use

    ./build/canpayloadof --cmd SET_CURRENT_PID --kp 1.2 --ki 0.2 --kd 0
    ./build/canpayloadof --decode "65 26 00 06 00 00 00 05"


## 3. Expected output

    > canpayloadof --cmd SET_CURRENT_PID --kp 1.2 --ki 0.2 --kd 0
    SET_CURRENT_PID: payload = [65 CC 4C CC 0C 00 00 0E]
      corresponding to kp = 1.199951 V/A, ki = 0.1999512 V/(A s), kd = 0 V s/A   (ks = 14)
      frame: id = 0x001 (from 0 to 1), size = 8
      Info::to_string() on the receiver: set<CURRENT_PID = {...}, MotIndex::one>

The line `Info::to_string()` shows only the `int16_t` values if `embot_prot_can_motor.h` is the one of robotology
devel, and also the effective floating point values if it has the change that adds them.


## 4. After a change and troubleshooting

| Situation | What to do |
|-----------|------------|
| the sources changed | `cmake --build build` (no need to configure again) |
| `cannot find .../embot/core/embot_core_binary.cpp` | wrong `-DICUB_FWSH`: give the real folder of icub-firmware-shared, w/ `/` |
| `cannot find -lasan` / `-lubsan` on Windows | the folder `build` remembers `EMBOT_SANITIZE=ON`: delete it and configure again |
| anything odd in the configuration (other compiler, other CMake, changed options) | delete `build` and configure again: `Remove-Item -Recurse -Force build` (Windows), `rm -rf build` (Linux) |
| `g++` / `cmake` not found on Windows | open a new PowerShell after changing the PATH; check w/ `where.exe` |

The folder `build` must not be committed: add `build/` to a `.gitignore` in `test`.
