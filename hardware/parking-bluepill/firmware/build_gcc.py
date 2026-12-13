"""本机没有 PlatformIO 时,直接用它留下的工具链编译(等价于 pio run)。
用法: python build_gcc.py <U8g2库目录>   产物在 %TEMP%\\parking_build\\firmware.elf / .bin
装了 PlatformIO 的话直接 `pio run -t upload` 即可,用不到这个脚本。"""
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

PIO = Path.home() / ".platformio" / "packages"
BIN = PIO / "toolchain-gccarmnoneeabi" / "bin"
FW = PIO / "framework-arduinoststm32"
CMSIS = PIO / "framework-cmsis" / "CMSIS"
VARIANT = FW / "variants" / "STM32F1xx" / "F103C8T_F103CB(T-U)"

here = Path(__file__).resolve().parent
u8g2 = Path(sys.argv[1]).resolve() / "src"
out = Path(tempfile.gettempdir()) / "parking_build"  # 纯英文路径,避免 gcc 处理中文路径出错
shutil.rmtree(out, ignore_errors=True)
shutil.copytree(here / "src", out / "src")

defines = [
    "STM32F1", "STM32F103xB", "STM32F1xx", "ARDUINO=10808", "ARDUINO_ARCH_STM32", "NDEBUG",
    "ARDUINO_BLUEPILL_F103C8", 'BOARD_NAME="BLUEPILL_F103C8"', 'VARIANT_H="variant_PILL_F103Cx.h"',
    "HAL_UART_MODULE_ENABLED", "USE_HAL_DRIVER", "USE_FULL_LL_DRIVER", "EXTENDED_PIN_MODE",
    "VECT_TAB_OFFSET=0x0",
]
system = FW / "system"
includes = [
    out / "src",
    FW / "cores/arduino", FW / "cores/arduino/avr", FW / "cores/arduino/stm32",
    FW / "cores/arduino/api/deprecated", FW / "cores/arduino/api/deprecated-avr-comp",
    FW / "libraries/SrcWrapper/inc", FW / "libraries/SrcWrapper/inc/LL",
    system / "Drivers/STM32F1xx_HAL_Driver/Inc", system / "Drivers/STM32F1xx_HAL_Driver/Src",
    system / "STM32F1xx",
    CMSIS / "Core/Include",
    system / "Drivers/CMSIS/Device/ST/STM32F1xx/Include",
    system / "Drivers/CMSIS/Device/ST/STM32F1xx/Source/Templates/gcc",
    VARIANT,
    FW / "libraries/Wire/src", FW / "libraries/Servo/src", FW / "libraries/SPI/src", u8g2, u8g2 / "clib",
]
machine = ["-mcpu=cortex-m3", "-mthumb"]
common = machine + ["-Os", "-ffunction-sections", "-fdata-sections", "-nostdlib",
                    "--param", "max-inline-insns-single=500"]
common += [f"-D{d}" for d in defines] + [f"-I{p}" for p in includes]
cflags = ["-std=gnu17"]
cxxflags = ["-std=gnu++17", "-fno-threadsafe-statics", "-fno-rtti", "-fno-exceptions",
            "-fno-use-cxa-atexit"]

sources = []
for root in [out / "src", FW / "cores/arduino", FW / "libraries/SrcWrapper/src", VARIANT,
             FW / "libraries/Wire/src", FW / "libraries/Servo/src", FW / "libraries/SPI/src", u8g2]:
    sources += [p for p in sorted(root.rglob("*")) if p.suffix in (".c", ".cpp", ".S")]


def compile_one(item):
    i, src = item
    obj = out / f"{i:04d}_{src.stem}.o"
    if src.suffix == ".cpp":
        cmd = [BIN / "arm-none-eabi-g++.exe", *common, *cxxflags]
    elif src.suffix == ".c":
        cmd = [BIN / "arm-none-eabi-gcc.exe", *common, *cflags]
    else:
        cmd = [BIN / "arm-none-eabi-gcc.exe", *common, "-x", "assembler-with-cpp"]
    r = subprocess.run([*map(str, cmd), "-c", str(src), "-o", str(obj)], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{src}\n{r.stderr[:3000]}")
    if src.parent == out / "src" and r.stderr:
        print(r.stderr)
    return obj


with ThreadPoolExecutor(os.cpu_count()) as pool:
    objects = list(pool.map(compile_one, enumerate(sources)))

rsp = out / "objects.rsp"
rsp.write_text("\n".join(f'"{o.as_posix()}"' for o in objects))
elf = out / "firmware.elf"
subprocess.run([str(BIN / "arm-none-eabi-g++.exe"), *machine, "-Os", "--specs=nano.specs",
                "-Wl,--gc-sections,--relax", "-Wl,--entry=Reset_Handler",
                "-Wl,--defsym=LD_MAX_SIZE=65536", "-Wl,--defsym=LD_MAX_DATA_SIZE=20480",
                "-Wl,--defsym=LD_FLASH_OFFSET=0x0", "-Wl,--default-script", f"-Wl,{system / 'ldscript.ld'}"
                if not (VARIANT / "ldscript.ld").exists() else f"-Wl,{VARIANT / 'ldscript.ld'}",
                f"@{rsp}", "-Wl,--start-group", "-lc", "-lm", "-lgcc", "-lstdc++", "-Wl,--end-group",
                "-o", str(elf)], check=True)
subprocess.run([str(BIN / "arm-none-eabi-objcopy.exe"), "-O", "binary", str(elf), str(out / "firmware.bin")],
               check=True)
subprocess.run([str(BIN / "arm-none-eabi-size.exe"), str(elf)], check=True)
