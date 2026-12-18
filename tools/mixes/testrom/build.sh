#!/bin/sh
# Builds mixtest.gba (needs GNU binutils for arm-none-eabi).
set -eu
cd "$(dirname "$0")"
arm-none-eabi-as -mcpu=arm7tdmi -o mixtest.o mixtest.s
printf 'SECTIONS { . = 0x08000000; .text : { *(.text*) } }\n' > mixtest.ld
arm-none-eabi-ld -T mixtest.ld -o mixtest.elf mixtest.o
arm-none-eabi-objcopy -O binary mixtest.elf mixtest.gba
rm -f mixtest.o mixtest.ld mixtest.elf
chmod 644 mixtest.gba
