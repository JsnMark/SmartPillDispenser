# Getting the System Running

The system has four parts. Data flows left to right:

```
ESP32 (firmware/) --MQTT over TLS--> EMQX broker --MQTT--> Python server (server/) --HTTP :8000--> Qt app (qtApplication/)
```

Set them up in this order: broker, server, ESP32, Qt app. Each part reconnects on its own, so after the first setup you can start them in any order.

### 1. MQTT broker (EMQX)

1. Create a free **Serverless** deployment at [EMQX Cloud](https://www.emqx.com/en/cloud).
2. In the deployment's **Overview**, note the **MQTT over TLS** address and port, e.g. `abc123.ala.us-east-1.emqxsl.com`, port `8883`.
3. Download the **CA certificate** from the same page and save it somewhere outside the repo (e.g. `~/emqxsl-ca.crt`). The Python server uses it. The firmware already has this CA (DigiCert Global Root G2) in `firmware/include/ca_cert.h`.
4. Under **Access Control → Authentication**, add a username and password. The ESP32 and the server can share one, or you can make one each.

Topics live under `pilldispenser/dispenser-1/`. To change that, edit both `MQTT_TOPIC_BASE` in `firmware/include/config.h` and the `MQTT_TOPIC_BASE` environment variable for the server.

### 2. Python server (`server/`)

Needs Python 3.9 or newer.

```sh
cd server
python3 -m venv .venv
source .venv/bin/activate          # Windows: .venv\Scripts\activate
pip install -r requirements.txt

export MQTT_HOST=abc123.ala.us-east-1.emqxsl.com   # no mqtts://, no port
export MQTT_USERNAME=<broker username>
export MQTT_PASSWORD=<broker password>
export MQTT_CA_FILE=~/emqxsl-ca.crt
python server.py
```

On Windows PowerShell, use `$env:MQTT_HOST = "..."` instead of `export`.

- The server's HTTP API listens on port **8000**: `/status`, `/ultrasonic/latest`, and `/ultrasonic?since=<seq>`. Open `http://127.0.0.1:8000/status` to check that it's connected to the broker.
- Logs go to the terminal and to `server/logs/server.log`.
- Optional variables: `MQTT_PORT` (default `8883`), `MQTT_TOPIC_BASE` (default `pilldispenser/dispenser-1`), and `DEVICE_PUBKEY`. See the ESP32 section for `DEVICE_PUBKEY`.

### 3. ESP32 (`firmware/`)

**Wiring.** The GPIO pins are set in `firmware/include/config.h`. If you change a pin there, update this table too.

| Part | Part pin | ESP32 pin |
| --- | --- | --- |
| HC-SR04 ultrasonic sensor | VCC | 5V (VIN) |
| | GND | GND |
| | TRIG | GPIO 12 |
| | ECHO | GPIO 14 (see the ECHO note below) |
| ULN2003 stepper driver board | + (5–12V) | 5V (VIN) |
| | − | GND |
| | IN1 | GPIO 27 |
| | IN2 | GPIO 26 |
| | IN3 | GPIO 25 |
| | IN4 | GPIO 33 |
| 28BYJ-48 stepper motor | 5-pin plug | the ULN2003 board's white connector (it's keyed) |
| ATECC608A, Qwiic (optional) | 3.3V | 3V3 |
| | GND | GND |
| | SDA | GPIO 21 |
| | SCL | GPIO 22 |

Notes:
- **Common ground:** every GND has to be connected to the ESP32's GND. This includes the GND of a separate 5V supply if the stepper runs off one.
- **The ESP32's 5V pin** (labelled VIN or 5V) only carries 5V when the board is powered over USB. The stepper can draw a few hundred mA, which a computer's USB port can usually supply. If the ESP32 resets when the motor turns, power the ULN2003 from a separate 5V supply and connect its ground to the ESP32's GND.
- **ECHO voltage:** the HC-SR04 drives ECHO at 5V, but ESP32 GPIOs are 3.3V. Use a voltage divider: ECHO → 1 kΩ → GPIO 14, and GPIO 14 → 2 kΩ → GND. Connecting ECHO straight to GPIO 14 often works, but it runs the pin above its rating.
- **Qwiic:** with a Qwiic-to-jumper cable, the colors are black = GND, red = 3.3V, blue = SDA, yellow = SCL. Never connect the ATECC608A to 5V.
- **Stepper direction:** if the motor turns the wrong way, change `STEPPER_CW_DIR` in `config.h` instead of rewiring.

**Flash it:**
1. Install the **PlatformIO** extension in VS Code, then open the `firmware` folder (or the workspace, see *Development Instructions* below).
2. Connect the board over USB. Click **Upload** (→) in the PlatformIO status bar, then **Serial Monitor** (🔌). The monitor runs at 115200 baud. PlatformIO installs the libraries from `platformio.ini` on the first build.

**Provision WiFi and broker credentials.** Credentials are never compiled in. You type them once over the serial monitor, and the board stores them in its flash.
1. On the first boot the board sees that nothing is saved and asks for the WiFi SSID, the WiFi password, the MQTT host (the address from step 1), the MQTT username, and the MQTT password. The ESP32 only joins **2.4 GHz** networks.
2. To change the credentials later, type `PROVISION` within 3 seconds of boot, or at any time while it's running. Type `FORGET` to erase them.
3. Other serial commands: `HELP`, `STATUS` (WiFi, MQTT, and secure element state), `PUBKEY`.

Once it's connected, the server prints `ESP32 is online` and starts logging distance readings.

**Optional: signed payloads with the ATECC608A.** Set `USE_ATECC608A = true` in `config.h`. The chip must already be provisioned (config and data zones locked, with a P-256 key in slot 0). This firmware never locks the chip, because locking is permanent. When signing is on, the ESP32 signs every payload and the server marks each one `verified: true/false`. To make the server trust only this device's key, run `PUBKEY` on the serial monitor and start the server with `export DEVICE_PUBKEY=<those 128 hex chars>`.

### 4. Qt app (`qtApplication/`)

1. Follow the [Qt application](#qt-application-qtapplication) section below to install Qt 6.8+ and set up VS Code.
2. The app icon isn't in git. Put a PNG at `qtApplication/assets/icons/cat.png` before building, or the build fails.
3. Build and run it. The app polls the server at `http://127.0.0.1:8000`. If the server runs on another machine, set `SERVER_URL` before launching, e.g. `SERVER_URL=http://192.168.1.20:8000`.
4. The **Dev Page** (in the sidebar) shows whether the server and the ESP32 are connected.

# Development Instructions

### See Everything 

- Open up VSCode
- Turn off Restricted Mode 
- File > Open Workspace from File > double click on the "project.code-workspace" file
- You will see the root directory, and the specified folders on the Explorer sidebar. For example /firmware appears in both the root directory and on its own. This is so that the PlatformIO extension works without only opening the firmware folder via PlatformIO.
- Install the recommended extensions when VS Code prompts you (PlatformIO for `firmware`; Qt, CMake Tools, clangd and C/C++ for `qtApplication`).

### See what you need
- Open up VSCode
- FIle > Open Folder of either /firmware or /qtApplication

## Qt application (`qtApplication`)

### Prerequisites
- **Qt 6.8 or newer** with the Qt Quick module, installed via the [Qt Online Installer](https://www.qt.io/download-qt-installer). The installer also provides CMake and Ninja.
- A C++ compiler: Xcode Command Line Tools on macOS (`xcode-select --install`), MSVC or MinGW on Windows, GCC/Clang on Linux.

### First-time setup in VS Code
1. Command Palette → **Qt: Register Qt Installation** → select your Qt install folder (e.g. `~/Qt` or `C:\Qt`).
2. In the CMake status bar, make sure the active project is **qtApplication**.
3. Command Palette → **CMake: Select a Kit** → choose the Qt kit (e.g. `Qt-6.x.x-macos-...`). Don't pick a plain compiler kit; it won't know where Qt is.
4. Run **CMake: Configure** (or just build once). This generates `build/Debug/compile_commands.json`, which IntelliSense needs.

### IntelliSense (clangd)
IntelliSense for `qtApplication` comes from the **clangd** extension, not the Microsoft C/C++ extension (its IntelliSense is turned off for this folder because it can't resolve Qt's macOS framework headers). The C/C++ extension is still required for debugging.
- **macOS:** clangd ships with the Xcode Command Line Tools; the extension finds it automatically.
- **Windows/Linux:** when the clangd extension asks to download clangd, click **Install**.
- clangd reads `build/Debug/compile_commands.json` (configured in `qtApplication/.clangd`), so configure a **Debug** build at least once.
- Open C++ files through the **qtApplication** folder in the Explorer.

### Build & run
- **Build:** F7 (or the Build button in the status bar). Output goes to `qtApplication/build/<BuildType>/`.
- **Run:** Shift+F5, or the ▶ button in the status bar.
- **Debug:** Run and Debug panel → "Debug Qt Application with cppdbg" (or "C++/QML" to also debug QML) → F5.

### Windows notes
- **Clone to a short path** without spaces or parentheses, e.g. `C:\dev\SmartPillDispenser`. Qt's QML build creates deeply nested files and can hit Windows' 260-character path limit. Avoid OneDrive-synced folders like `Documents`.
- **Pick a compiler in the Qt installer:**
  - **MinGW** (easiest): the installer includes the compiler. Select the Qt MinGW kit in VS Code. Debug with "Debug Qt Application with cppdbg" or "C++/QML".
  - **MSVC 2022**: also install Visual Studio 2022 or the VS Build Tools with the "Desktop development with C++" workload. Select the Qt MSVC kit in VS Code. Debug with "Debug Qt Application with cppvsdbg (Windows MSVC)" or "C++/QML (Windows MSVC)".
  - The kit must match the Qt build you installed (MinGW Qt ↔ MinGW kit, MSVC Qt ↔ MSVC kit).
- **"Qt6Core.dll was not found" when running:** Windows can't find the Qt DLLs. Launch through one of the debug configurations above (they add Qt to `PATH`), or add `C:\Qt\6.x.x\<compiler>\bin` to your `PATH`.

### Troubleshooting
- **Red squiggles on Qt includes:**
  - Check the error's source. `clang(...)` → run **CMake: Configure** (Debug), then **clangd: Restart language server**. `C/C++(1696)` → the Microsoft parser is still active; run **Developer: Reload Window** and reopen the file from the **qtApplication** folder.
  - MinGW users seeing errors on standard headers (e.g. `<type_traits>`): make sure your MinGW `g++` matches the `--query-driver` pattern in `project.code-workspace`, then restart clangd.
- **Strange configure/build errors after switching kits:** **CMake: Delete Cache and Reconfigure**.
- Avoid spaces and parentheses in the path to the project; some Qt-generated build steps don't handle them.
