 /****************************************************************************
 * Target definition for Martendo32-IPS
 * Guide: https://github.com/hagbardZ/Martendo32
 * Command to build: python rg_tool.py --target martendo32-ips-hdmi build-img --no-networking
 ****************************************************************************/
#define RG_TARGET_NAME             "MARTENDO32-IPS-HDMI"


/****************************************************************************
 * Status LED                                                               *
 ****************************************************************************/
// #define RG_LED_DRIVER               1   // 1 = GPIO
// #define RG_GPIO_LED                 GPIO_NUM_NC
// #define RG_GPIO_LED_INVERT          // Uncomment if the LED is active LOW


/****************************************************************************
 * I2C / GPIO Extender                                                      *
 ****************************************************************************/
// #define RG_I2C_GPIO_DRIVER          0   // 1 = AW9523, 2 = PCF9539, 3 = MCP23017, 4 = PCF8575
// #define RG_I2C_GPIO_ADDR            0x00
// #define RG_GPIO_I2C_SDA             GPIO_NUM_NC
// #define RG_GPIO_I2C_SCL             GPIO_NUM_NC


/****************************************************************************
 * Storage                                                                  *
 ****************************************************************************/
#define RG_STORAGE_ROOT             "/sd"
// #define RG_STORAGE_SDSPI_HOST       SPI3_HOST
// #define RG_STORAGE_SDSPI_SPEED      SDMMC_FREQ_DEFAULT
// #define RG_GPIO_SDSPI_MISO          GPIO_NUM_NC
// #define RG_GPIO_SDSPI_MOSI          GPIO_NUM_NC
// #define RG_GPIO_SDSPI_CLK           GPIO_NUM_NC
// #define RG_GPIO_SDSPI_CS            GPIO_NUM_NC
#define RG_STORAGE_SDMMC_HOST          SDMMC_HOST_SLOT_1
#define RG_STORAGE_SDMMC_SPEED         SDMMC_FREQ_HIGHSPEED // SDMMC_FREQ_PROBING, SDMMC_FREQ_HIGHSPEED or SDMMC_FREQ_DEFAULT
#define RG_GPIO_SDMMC_CLK              GPIO_NUM_42
#define RG_GPIO_SDMMC_CMD              GPIO_NUM_41
#define RG_GPIO_SDMMC_D0               GPIO_NUM_43
#define RG_GPIO_SDMMC_D1               GPIO_NUM_44
#define RG_GPIO_SDMMC_D2               GPIO_NUM_39
#define RG_GPIO_SDMMC_D3               GPIO_NUM_40
// #define RG_STORAGE_FLASH_PARTITION  "vfs"
#define RG_STORAGE_USBOTG_HOST        // USB Host Mass Storage, mounted at "/usb0" (USB_DM/DP = module pins 16/17)
#define RG_INPUT_USB_GAMEPAD          // USB HID gamepad on the USB host port; comment out to disable


/****************************************************************************
 * Audio                                                                    *
 ****************************************************************************/
#define RG_AUDIO_USE_INT_DAC        0   // 0 = Disable, 1 = GPIO25, 2 = GPIO26, 3 = Both
#define RG_AUDIO_USE_EXT_DAC        1   // 0 = Disable, 1 = Enable
#define RG_BLUETOOTH_WROOM          1   // WROOM-32 I2S->BT bridge (Launcher -> Options -> Bluetooth)
#define RG_GPIO_BTLINK_TX           GPIO_NUM_8  // P4 IO8 -> WROOM GPIO18 (RX)
#define RG_GPIO_BTLINK_RX           GPIO_NUM_9  // P4 IO9 <- WROOM GPIO23 (TX)
#define RG_AUDIO_MONO_OUT        1   // 0 = Stereo output, 1 = Mix stereo to mono
#define RG_GPIO_SND_I2S_BCK         GPIO_NUM_49
#define RG_GPIO_SND_I2S_WS          GPIO_NUM_48
#define RG_GPIO_SND_I2S_DATA        GPIO_NUM_50
#define RG_GPIO_SND_AMP_ENABLE      GPIO_NUM_47
// #define RG_GPIO_SND_AMP_ENABLE_INVERT // Uncomment if the mute = HIGH
//#define RG_POTENTIOMETER_ADC {ADC_UNIT_2, ADC_CHANNEL_4, ADC_ATTEN_DB_11, 4095, 1775} // Last two numbers are RAW_MIN, RAW_MAX
#define RG_POTENTIOMETER_ADC {ADC_UNIT_2, ADC_CHANNEL_2, ADC_ATTEN_DB_12, 3300, 0} // Last two numbers are RAW_MIN, RAW_MAX
// You can use serial log to confirm the highest and lowest, also min & max can be swapped to invert the action.
#define RG_POTENTIOMETER_UPDATE_THRESHOLD 5   // Percentage threshold to prevent volume changes from small ADC fluctuations
#define RG_POTENTIOMETER_UPDATE_INTERVAL  (100 * 1000)   // Update interval in microseconds (update every 100ms)
/****************************************************************************
 * Video                                                                    *
 ****************************************************************************/
#define RG_SCREEN_DRIVER            0   // 0 = ILI9341/ST7789
#define RG_SCREEN_HOST              SPI2_HOST
#define RG_SCREEN_SPEED             SPI_MASTER_FREQ_40M // SPI_MASTER_FREQ_40M or SPI_MASTER_FREQ_80M
#define RG_SCREEN_BACKLIGHT         1
#define RG_SCREEN_WIDTH             320
#define RG_SCREEN_HEIGHT            240
#define RG_SCREEN_ROTATION          6   // Possible values are 0-7 (you'll have to experiment)
#define RG_SCREEN_RGB_BGR           1   // Possible values are 0-1 (change if colors are bad)
#define RG_SCREEN_PIXEL_FORMAT      0   // Possible values are 0=565_BE, 1=565_LE
#define RG_SCREEN_VISIBLE_AREA      {0, 0, 0, 0}  // Left, Top, Right, Bottom
#define RG_SCREEN_SAFE_AREA         {0, 0, 0, 0}  // Left, Top, Right, Bottom
#define RG_SCREEN_PARTIAL_UPDATES   1
#define RG_SCREEN_INIT()                                                                                         \
    /*ILI9341_CMD(0x21); */ /*IPS pannel needs no inversion ... 20260423 S.Beha*/                      /* Inversion */                                                     \
    ILI9341_CMD(0xC0, 0x1B);                 /* Power control   //VRH[5:0] */                                    \
    ILI9341_CMD(0xC1, 0x12);                 /* Power control   //SAP[2:0];BT[3:0] */                            \
    ILI9341_CMD(0xC5, 0x32, 0x3C);           /* VCM control */                                                   \
    ILI9341_CMD(0xC7, 0x91);                 /* VCM control2 */                                                  \
    ILI9341_CMD(0xB2, 0x0C, 0x0C, 0x00, 0x33, 0x33);  /* Porch Setting (0x0C, 0x0C=Std or 0x0F, 0x0F=Slow */     \
    ILI9341_CMD(0xC6, 0x03);          /* ST7789 Frame Rate Control (0F=60, 07 to 00=75 to 119, 6Hz steps) */     \
    ILI9341_CMD(0xB6, 0x0A, 0x82);           /* Gate Scan Direction (82=Std, A2=Inv, 22=Alt) */                  \
    ILI9341_CMD(0xF6, 0x01, 0x00);           /* Interface Control (01=Std, 21=Interleave */                      \
    ILI9341_CMD(0xE0, 0xD0, 0x00, 0x05, 0x0E, 0x15, 0x0D, 0x37, 0x43, 0x47, 0x09, 0x15, 0x12, 0x16, 0x19);       \
    ILI9341_CMD(0xE1, 0xD0, 0x00, 0x05, 0x0D, 0x0C, 0x06, 0x2D, 0x44, 0x40, 0x0E, 0x1C, 0x18, 0x16, 0x19);       \


#define RG_GPIO_LCD_MISO            GPIO_NUM_18
#define RG_GPIO_LCD_MOSI            GPIO_NUM_19
#define RG_GPIO_LCD_CLK             GPIO_NUM_22
#define RG_GPIO_LCD_CS              GPIO_NUM_20
#define RG_GPIO_LCD_DC              GPIO_NUM_21
#define RG_GPIO_LCD_RST             GPIO_NUM_23
#define RG_GPIO_LCD_BCKL            GPIO_NUM_17
// #define RG_GPIO_LCD_BCKL_INVERT  // Uncomment if the LED is active LOW


/****************************************************************************
 * Input                                                                    *
 ****************************************************************************/
// Refer to rg_input.h to see all available RG_KEY_* and RG_GAMEPAD_*_MAP types
// D-Pad source selector: 1 = Adafruit 2765 analog thumbstick (ADC), 0 = d-pad buttons (GPIO)
#ifndef RG_GAMEPAD_DPAD_SOURCE_STICK
#define RG_GAMEPAD_DPAD_SOURCE_STICK   0
#endif

#if defined(RG_GAMEPAD_DPAD_SOURCE_STICK) && RG_GAMEPAD_DPAD_SOURCE_STICK
#define RG_GAMEPAD_ADC_MAP {\
    {RG_KEY_UP,    ADC_UNIT_2, ADC_CHANNEL_4, ADC_ATTEN_DB_12, 0, 1024},\
    {RG_KEY_RIGHT, ADC_UNIT_2, ADC_CHANNEL_3, ADC_ATTEN_DB_12, 3072, 4095},\
    {RG_KEY_DOWN,  ADC_UNIT_2, ADC_CHANNEL_4, ADC_ATTEN_DB_12, 3072, 4095},\
    {RG_KEY_LEFT,  ADC_UNIT_2, ADC_CHANNEL_3, ADC_ATTEN_DB_12, 0, 1024},\
}
#define RG_GAMEPAD_GPIO_MAP {\
    {RG_KEY_START,  .num = GPIO_NUM_46, .pullup = 1, .level = 0},\
    {RG_KEY_SELECT, .num = GPIO_NUM_45, .pullup = 1, .level = 0},\
    {RG_KEY_A,      .num = GPIO_NUM_26, .pullup = 1, .level = 0},\
    {RG_KEY_B,      .num = GPIO_NUM_27, .pullup = 1, .level = 0},\
    {RG_KEY_X,      .num = GPIO_NUM_13, .pullup = 1, .level = 0},\
    {RG_KEY_Y,      .num = GPIO_NUM_12, .pullup = 1, .level = 0},\
    {RG_KEY_L,      .num = GPIO_NUM_11, .pullup = 1, .level = 0},\
    {RG_KEY_R,      .num = GPIO_NUM_14, .pullup = 1, .level = 0},\
}
#else
#define RG_GAMEPAD_GPIO_MAP {\
    {RG_KEY_LEFT,   .num = GPIO_NUM_4,  .pullup = 1, .level = 0},\
    {RG_KEY_RIGHT,  .num = GPIO_NUM_2,  .pullup = 1, .level = 0},\
    {RG_KEY_UP,     .num = GPIO_NUM_5,  .pullup = 1, .level = 0},\
    {RG_KEY_DOWN,   .num = GPIO_NUM_3,  .pullup = 1, .level = 0},\
    {RG_KEY_START,  .num = GPIO_NUM_46, .pullup = 1, .level = 0},\
    {RG_KEY_SELECT, .num = GPIO_NUM_45, .pullup = 1, .level = 0},\
    {RG_KEY_A,      .num = GPIO_NUM_26, .pullup = 1, .level = 0},\
    {RG_KEY_B,      .num = GPIO_NUM_27, .pullup = 1, .level = 0},\
    {RG_KEY_X,      .num = GPIO_NUM_13, .pullup = 1, .level = 0},\
    {RG_KEY_Y,      .num = GPIO_NUM_12, .pullup = 1, .level = 0},\
    {RG_KEY_L,      .num = GPIO_NUM_11, .pullup = 1, .level = 0},\
    {RG_KEY_R,      .num = GPIO_NUM_14, .pullup = 1, .level = 0},\
}
#endif
#define RG_GAMEPAD_VIRT_MAP {\
    {RG_KEY_MENU,   .src = RG_KEY_START | RG_KEY_SELECT},\
    {RG_KEY_OPTION, .src = RG_KEY_START | RG_KEY_A},\
}


/****************************************************************************
 * Battery                                                                  *
 ****************************************************************************/
#define RG_BATTERY_DRIVER            1   // 1 = ADC, 2 = MRGC
#define RG_BATTERY_ADC_UNIT          ADC_UNIT_1
#define RG_BATTERY_ADC_CHANNEL       ADC_CHANNEL_0
#define RG_BATTERY_CALC_PERCENT(raw) (((raw) * 2.f - 3300.f) / (4100.f - 3300.f) * 100.f)
#define RG_BATTERY_CALC_VOLTAGE(raw) ((raw) * 2.f * 0.001f)


/****************************************************************************
 * Updater                                                                  *
 ****************************************************************************/
#define RG_UPDATER_ENABLE               1
#define RG_UPDATER_APPLICATION          RG_APP_FACTORY
#define RG_UPDATER_DOWNLOAD_LOCATION    RG_STORAGE_ROOT "/retro-go/updates"



/****************************************************************************
 * Miscellaneous                                                            *
 ****************************************************************************/
#define RG_RECOVERY_BTN                 RG_KEY_SELECT // Keep this button pressed to open the recovery menu

#define RG_CUSTOM_PLATFORM_INIT() \
    /* Arbitrary code executed very early during retro-go init */

// See components/retro-go/config.h for more things you can define here!
