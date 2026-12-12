$ErrorActionPreference = 'Stop'
$bin = "$env:USERPROFILE\.platformio\packages\toolchain-gccarmnoneeabi\bin"
Push-Location $PSScriptRoot
try {
    python ..\tools\make_font.py
    if ($LASTEXITCODE) { throw 'font generation failed' }
    & "$bin\arm-none-eabi-gcc.exe" -mcpu=cortex-m3 -mthumb -Os -g -std=gnu99 -Wall -Wextra `
        -ffreestanding -fno-tree-loop-distribute-patterns -nostdlib `
        -T stm32f103.ld startup.c main.c -o lamp.elf -lgcc
    if ($LASTEXITCODE) { throw 'compile failed' }
    & "$bin\arm-none-eabi-objcopy.exe" -O ihex lamp.elf lamp.hex
    & "$bin\arm-none-eabi-objcopy.exe" -O binary lamp.elf lamp.bin
    & "$bin\arm-none-eabi-size.exe" lamp.elf
} finally {
    Pop-Location
}
