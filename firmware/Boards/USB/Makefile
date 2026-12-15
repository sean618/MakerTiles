# Command-line build of the STM32F103 USB master alongside the CubeIDE project.
ARM ?= arm-none-eabi-
OUT ?= build
TARGET = $(OUT)/USB
LIB = Middlewares/ST/STM32_USB_Device_Library
HAL = Drivers/STM32F1xx_HAL_Driver
LINK = STM32F103C8TX_FLASH.ld
FLAGS = -mcpu=cortex-m3 -mthumb -Os -g -ffunction-sections -fdata-sections -flto --specs=nano.specs
INC = -DSTM32F103xB -DUSE_HAL_DRIVER -ICore -ICore/Inc -I../../../protocol \
      -IDrivers/CMSIS/Include -IDrivers/CMSIS/Device/ST/STM32F1xx/Include \
      -I$(HAL)/Inc -IUSB_DEVICE/App -IUSB_DEVICE/Target -I$(LIB)/Core/Inc -I$(LIB)/Class/CDC/Inc
C = $(wildcard Core/Src/*.c $(HAL)/Src/*.c USB_DEVICE/App/*.c USB_DEVICE/Target/*.c \
    $(LIB)/Core/Src/*.c $(LIB)/Class/CDC/Src/*.c) Core/Libraries/useful.c
CPP = Core/Src/board.cpp Core/Libraries/myAssert.cpp Core/stm32/stm32F1SpiMaster.cpp Core/stm32/stm32F1Usb.cpp Core/microbus/microbus.cpp
OBJ = $(addprefix $(OUT)/,$(C:.c=.o) $(CPP:.cpp=.o)) $(OUT)/startup.o

.PHONY: all
all: $(TARGET).elf
	$(ARM)size $<
	$(ARM)objcopy -O binary $< $(TARGET).bin
$(TARGET).elf: $(OBJ) $(LINK)
	$(ARM)g++ $(FLAGS) --specs=nosys.specs -Wl,-u,_isatty,-u,_fstat,--gc-sections,-Map=$(TARGET).map -T$(LINK) $(OBJ) -o $@
$(OUT)/startup.o: Core/Startup/startup_stm32f103c8tx.s Makefile
	@mkdir -p $(@D)
	$(ARM)gcc $(FLAGS) -c $< -o $@
$(OUT)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(ARM)gcc $(FLAGS) $(INC) -MMD -MP -c $< -o $@
$(OUT)/%.o: %.cpp Makefile
	@mkdir -p $(@D)
	$(ARM)g++ $(FLAGS) $(INC) -MMD -MP -std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics -c $< -o $@
-include $(OBJ:.o=.d)
