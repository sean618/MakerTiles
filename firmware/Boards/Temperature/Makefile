TARGET := build/Temperature
HAL := Drivers/STM32G0xx_HAL_Driver
C_SRCS := $(wildcard Core/Src/*.c Core/Libraries/External/tmp102.c $(HAL)/Src/*.c)
CPP_SRCS := Core/Src/board.cpp Core/Libraries/myAssert.cpp Core/Libraries/hdc1080.cpp Core/Libraries/temperatureSensor.cpp \
            Core/stm32/stm32Node.cpp Core/microbus/microbus.cpp
OBJECTS := $(addprefix build/,$(C_SRCS:.c=.o) $(CPP_SRCS:.cpp=.o)) build/startup.o
ARCH := -mcpu=cortex-m0plus -mthumb -Os -flto --specs=nano.specs
FLAGS := $(ARCH) -MMD -MP -ffunction-sections -fdata-sections -DSTM32G030xx -DUSE_HAL_DRIVER \
         -ICore -ICore/Inc -I$(HAL)/Inc -IDrivers/CMSIS/Include \
         -IDrivers/CMSIS/Device/ST/STM32G0xx/Include -I../../../protocol
LINKER := STM32G030F6PX_FLASH.ld
.PHONY: all clean
all: $(TARGET).bin

# Keep newlib syscall hooks visible when its archive is pulled in after LTO.
build/Core/Src/syscalls.o: FLAGS += -fno-lto
build/%.o: %.c
	@mkdir -p $(@D)
	arm-none-eabi-gcc $(FLAGS) -std=gnu11 -c $< -o $@
build/%.o: %.cpp
	@mkdir -p $(@D)
	arm-none-eabi-g++ $(FLAGS) -std=gnu++20 -Wno-volatile -fno-exceptions -fno-rtti -fno-threadsafe-statics -c $< -o $@
build/startup.o: Core/Startup/startup_stm32g030f6px.s
	@mkdir -p $(@D)
	arm-none-eabi-gcc $(ARCH) -c $< -o $@
$(TARGET).elf: $(OBJECTS) $(LINKER)
	arm-none-eabi-g++ $(ARCH) --specs=nosys.specs -T$(LINKER) -Wl,--gc-sections,-Map=$(TARGET).map $(OBJECTS) -o $@
	arm-none-eabi-size $@
$(TARGET).bin: $(TARGET).elf
	arm-none-eabi-objcopy -O binary $< $@
clean:
	rm -rf build
-include $(OBJECTS:.o=.d)
