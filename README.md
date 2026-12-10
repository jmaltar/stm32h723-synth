# stm32h723-synth

A real-time polyphonic synthesizer on an STM32H723 (Cortex-M7 at 400 MHz), built on the [synth](https://github.com/jmaltar/synth) engine, which is included as a git submodule. It runs bare-metal: the entire signal path runs in the DMA interrupt, without allocations, and the caches of the processor are enabled. The board appears as a USB MIDI device: send notes from a DAW or route a MIDI keyboard with `aconnect`, and the sound comes out of a PCM5102A DAC at 48 kHz.

The voice type, its envelope and the number of voices are compile-time settings (see [Configuration](#configuration)), and the board keeps up with up to 58 FM voices or 175 voices of the simple type (see [Measured](#measured)). The other units of the engine, i.e., the plucked-string voice, several voice types in one synthesizer, the delay and the reverberator, can be used in this firmware as well; the README of the engine shows how.

The same engine runs in [stm32f411-synth](https://github.com/jmaltar/stm32f411-synth) (Cortex-M4), [esp32-s3-synth](https://github.com/jmaltar/esp32-s3-synth) (Xtensa LX7) and [desktop-synth](https://github.com/jmaltar/desktop-synth) (Linux).

## Hardware

- **Board**: WeAct STM32H723VGT6
- **CPU**: ARM Cortex-M7 @ 400 MHz (internal oscillator HSI at 64 MHz, PLL1 to 400 MHz, voltage scale VOS1). The microcontroller allows up to 550 MHz in VOS0, which this project does not use
- **Audio**: PCM5102A DAC via I2S1 (SPI1), 48 kHz stereo 16-bit, Philips standard (PLL3 audio clock: 64 MHz / 4 x 24 / 5 = 76.8 MHz, also from the HSI; the 25 MHz crystal of the board is not used)
- **MIDI**: USB OTG HS (TinyUSB device, appears as USB MIDI, full-speed embedded PHY, clocked from HSI48)
- **Debug**: UART4 @ 115200 baud (e.g. via [WeAct MiniDebugger](https://github.com/WeActStudio/WeActStudio.MiniDebugger))

### I2S wiring (to PCM5102A)

![STM32H723 setup](imgs/stm32h723.JPEG)

| STM32 pin | Function | PCM5102A pin |
|-----------|----------|--------------|
| PA4 | I2S1_WS | LCK |
| PA5 | I2S1_CK | BCK |
| PA7 | I2S1_SDO | DIN |

PCM5102A configuration pins:

| PCM5102A pin | Connect to |
|--------------|------------|
| FMT | GND |
| SCL | GND |
| DMP | GND |
| FLT | GND |
| GND | GND |
| VCC | 5V |
| XMT | 3.3V |

### USB

Connect the USB port of the board to a computer. It enumerates as a USB MIDI device. Send notes from a DAW, or route a hardware MIDI keyboard through the PC with `aconnect`:

```bash
# list MIDI ports
aconnect -l

# route a MIDI keyboard (e.g. client 24) to the synth (e.g. client 28)
aconnect 24:0 28:0
```

### UART debug

| STM32 pin | Function |
|-----------|----------|
| PA0 | UART4 TX |
| PA1 | UART4 RX |

Baud rate: 115200 8N1. The firmware prints nothing on this UART; a report of the time per block is prepared as a comment in the main loop of `Core/Src/main.cpp`.

## How it works

On boot, the synth engine computes its tables when the global `synth` object is constructed, i.e., before `main`. The firmware then sets up the MPU, enables the instruction cache and the data cache, and configures two PLLs: PLL1 drives the system clock at 400 MHz, PLL3 generates the I2S audio clock. The I2S peripheral starts a circular DMA transfer from a double-buffered audio buffer.

The DMA triggers two callbacks:
- **Half-complete** -- fills the first half of the buffer with fresh samples
- **Full-complete** -- fills the second half

Each callback calls `synth(buffer)`, which renders one block of audio (16 mono samples, written as 16 stereo frames = 32 int16 values) by summing all active voices. The whole DMA buffer holds 64 int16 values, i.e., 32 stereo frames.

In the main loop, `tud_task()` polls the USB stack and `midi_task()` reads incoming MIDI packets. Note on/off events are forwarded to the synth with interrupts briefly disabled to prevent races with the DMA callbacks.

### DMA buffer placement

The STM32H723 has multiple memory regions. DMA cannot access DTCM (Data Tightly Coupled Memory), so the audio buffer is explicitly placed in AXI SRAM:

```c
__attribute__((section(".dma_buffers"), aligned(dma_region_bytes)))
int16_t audio_buffer[audio_buffer_length];
```

### Caches

The instruction cache and the data cache of the Cortex-M7 are enabled at the start of `main`. The DMA reads the audio buffer from the AXI SRAM itself, so what the CPU writes to the buffer must not stay in the data cache. For this reason an MPU region makes the buffer non-cacheable: the buffer is aligned to the size of that region (a power of two, at least 32 bytes), and the region is set up before the caches are enabled. The other data of the firmware are in the DTCM, which the data cache does not serve.

To build the firmware without the caches:

```bash
cmake --preset Release -S . -DENABLE_CPU_CACHES=OFF
```

## Toolchain

- `gcc-arm-none-eabi` with C++20 support (built with 14.2)
- CMake >= 3.22 and Ninja
- [TinyUSB](https://github.com/hathach/tinyusb) sources. By default the copy that comes with the Pico SDK 2.3.1 is used, in `~/.pico-sdk/sdk/2.3.1/lib/tinyusb/src`
- OpenOCD (for flashing via ST-Link)

Install on Ubuntu/Debian:

```bash
sudo apt install gcc-arm-none-eabi cmake ninja-build openocd
```

## Build

Clone with submodules:

```bash
git clone --recurse-submodules https://github.com/jmaltar/stm32h723-synth.git
```

Build:

```bash
cmake --preset Release -S .
cmake --build build/Release -j$(nproc)
```

The Release build compiles every source file with `-O2`, without `-ffast-math` and without link-time optimization. The C++ sources are compiled with `-std=c++20`, without compiler extensions. Release is also the build type when none is given.

For debug (`-O0 -g3`):

```bash
cmake --preset Debug -S .
cmake --build build/Debug -j$(nproc)
```

To build against another checkout of the engine instead of the submodule:

```bash
cmake --preset Release -S . -DSYNTH_DIR=/path/to/synth
```

To use TinyUSB from another location:

```bash
cmake --preset Release -S . -DTINYUSB_DIR=/path/to/tinyusb/src
```

VS Code tasks: **Build Release**, **Build Debug**.

Note: clangd is configured to use `build/Release/compile_commands.json`, so build Release at least once for IDE features (go-to-definition, diagnostics) to work. After building, run **clangd: Restart language server** from the VS Code command palette.

## Flash

Connect a [WeAct MiniDebugger](https://github.com/WeActStudio/WeActStudio.MiniDebugger) (or any ST-Link V2 compatible probe) to the SWD header, then:

```bash
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
  -c 'program build/Release/stm32h723-synth.elf verify reset exit'
```

VS Code tasks: **Flash Debug**, **Flash Release**, **Clean Debug**, **Clean All (wipe build/)**.

## Configuration

- `SYNTH_N_VOICES=9` -- the number of voices that can sound together (set in `CMakeLists.txt`)
- The voice type and the block length (16 mono samples per DMA callback) are set at the top of `Core/Src/main.cpp`, e.g., `SimpleVoice<block_length>` instead of `FMVoice<block_length>`, or `FMVoice<block_length, ADSR_Ramp>` for the other envelope
- I2S DMA buffer: 64 int16 values (32 stereo frames), refilled in two halves of 16 frames, in AXI SRAM
- Caches: enabled, `-DENABLE_CPU_CACHES=OFF` builds the firmware without them
- DMA interrupt priority: 0 (highest). The USB interrupt has the same priority, so neither of the two interrupts the other

## Measured

With the measurement firmware in the directory `bench` of the [engine](https://github.com/jmaltar/synth), the build settings described above, `float` samples and blocks of 16 samples:

| Voice | Envelope | Cycles per voice and block | Share of the block period | Largest number of voices |
|-------|----------|---------------------------:|--------------------------:|-------------------------:|
| `FMVoice` | `ADSR_LI` | 2,427 | 1.82 % | 52 |
| `FMVoice` | `ADSR_Ramp` | 2,219 | 1.66 % | 58 |
| `SimpleVoice` | `ADSR_LI` | 831 | 0.62 % | 154 |
| `SimpleVoice` | `ADSR_Ramp` | 729 | 0.55 % | 175 |

The largest number of voices is the one up to which no block was missed, with notes added one at a time. With both caches disabled an FM voice takes 5,325 cycles instead of 2,427.
