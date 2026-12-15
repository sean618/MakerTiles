# Use the G030 CMSIS, startup and memory layout already shipped for Button.
ARM ?= arm-none-eabi-
G0 = ../Button
CMSIS = $(G0)/Drivers/CMSIS
LINK = $(G0)/STM32G030F6PX_FLASH.ld
OUT ?= build
TARGET = $(OUT)/Wireless
FLAGS = -mcpu=cortex-m0plus -mthumb -Os -g -ffunction-sections -fdata-sections -flto -DSTM32G030xx -I$(CMSIS)/Include -I$(CMSIS)/Device/ST/STM32G0xx/Include -I../../../protocol
CXXFLAGS = $(FLAGS) -fstack-usage -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-unused-parameter
.PHONY: all
all: $(TARGET).elf
	$(ARM)size $<
	$(ARM)objcopy -O binary $< $(TARGET).bin
$(TARGET).elf: main.cpp $(LINK) $(wildcard ../../../protocol/microbus/src/*.hpp ../../../protocol/wireless/*.hpp) Makefile
	mkdir -p $(OUT)
	$(ARM)gcc $(FLAGS) -c $(G0)/Core/Startup/startup_stm32g030f6px.s -o $(OUT)/startup.o
	$(ARM)gcc $(FLAGS) -c $(G0)/Core/Src/system_stm32g0xx.c -o $(OUT)/system.o
	$(ARM)g++ $(CXXFLAGS) -c main.cpp -o $(OUT)/board.o
	$(ARM)g++ $(CXXFLAGS) -nostartfiles --specs=nano.specs --specs=nosys.specs -T$(LINK) -Wl,--gc-sections,-Map=$(TARGET).map $(OUT)/startup.o $(OUT)/system.o $(OUT)/board.o -o $@
