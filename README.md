# stm32h723-synth

A real-time, bare-metal FM synthesizer running on an STM32H723 -- a Cortex-M7 at 400 MHz. Connect it to a PC via USB, send notes from a DAW or route a MIDI keyboard with `aconnect`, and get 9-voice polyphonic FM synthesis output through a PCM5102A DAC at 48 kHz. Same architecture as [stm32f411-synth](https://github.com/jmaltar/stm32f411-synth) but with more voices thanks to the faster core. Uses [synth](https://github.com/jmaltar/synth) as a git submodule for the shared synthesis engine.

## Hardware

- **Board**: WeAct STM32H723VGT6
- **CPU**: ARM Cortex-M7 @ 400 MHz (HSI 16 MHz, PLL1 to 400 MHz)
- **Audio**: PCM5102A DAC via I2S1 (SPI1), 48 kHz stereo 16-bit, Philips standard (PLL3 audio clock)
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

Connect the board's USB port to a computer. It enumerates as a USB MIDI device. Send notes from a DAW, or route a hardware MIDI keyboard through the PC with `aconnect`:

```bash
# list MIDI ports
aconnect -l

# route a MIDI keyboard (e.g. client 24) to the synth (e.g. client 28)
aconnect 24:0 28:0
```

### UART debug (optional)

| STM32 pin | Function |
|-----------|----------|
| PA0 | UART4 TX |
| PA1 | UART4 RX |

Connect the [WeAct MiniDebugger](https://github.com/WeActStudio/WeActStudio.MiniDebugger) to see boot messages, note on/off events, and voice state. Baud rate: 115200 8N1.

## How it works

On boot, the firmware configures two PLLs: PLL1 drives the system clock at 400 MHz, PLL3 generates the I2S audio clock. The I2S peripheral starts a circular DMA transfer from a double-buffered audio buffer.

The DMA triggers two callbacks:
- **Half-complete** -- fills the first half of the buffer with fresh samples
- **Full-complete** -- fills the second half

Each callback calls `synth(buffer)`, which renders one block of audio (16 mono samples = 64 stereo int16 values) by summing all active FM voices.

In the main loop, `tud_task()` polls the USB stack and `midi_task()` reads incoming MIDI packets. Note on/off events are forwarded to the synth with interrupts briefly disabled to prevent races with the DMA callbacks.

### DMA buffer placement

The STM32H723 has multiple memory regions. DMA cannot access DTCM (Data Tightly Coupled Memory), so the audio buffer is explicitly placed in AXI SRAM:

```c
__attribute__((section(".dma_buffers")))
int16_t audio_buffer[buffer_length];
```

## Toolchain

- `gcc-arm-none-eabi`
- CMake >= 3.22
- OpenOCD (for flashing via ST-Link)

Install on Ubuntu/Debian:

```bash
sudo apt install gcc-arm-none-eabi cmake openocd
```

## Build

Clone with submodules:

```bash
git clone --recurse-submodules https://github.com/jmaltar/stm32h723-synth
```

Build:

```bash
cmake --preset Debug -S .
cmake --build build/Debug -j$(nproc)
```

For release (with `-ffast-math` on synth sources):

```bash
cmake --preset Release -S .
cmake --build build/Release -j$(nproc)
```

VS Code tasks: **Build Debug**, **Build Release**.

Note: clangd is configured to use `build/Release/compile_commands.json`, so build Release at least once for IDE features (go-to-definition, diagnostics) to work. After building, run **clangd: Restart language server** from the VS Code command palette.

## Flash

Connect a [WeAct MiniDebugger](https://github.com/WeActStudio/WeActStudio.MiniDebugger) (or any ST-Link V2 compatible probe) to the SWD header, then:

```bash
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
  -c 'program build/Debug/stm32h723-synth.elf verify reset exit'
```

VS Code tasks: **Flash Debug**, **Flash Release**, **Clean Debug**, **Clean All (wipe build/)**.

## Configuration

- `SYNTH_N_VOICES=9` -- 9 voices of FM synthesis (set in CMakeLists.txt)
- I2S DMA buffer: 64 stereo samples, double-buffered, in AXI SRAM
- DMA interrupt priority: 0 (highest)
