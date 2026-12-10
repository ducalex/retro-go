idf_component_register(
    SRCS
        src/tusb.c
        src/common/tusb_fifo.c
        src/host/usbh.c
        src/host/hub.c
        src/class/hid/hid_host.c
        src/class/msc/msc_host.c
        src/portable/synopsys/dwc2/hcd_dwc2.c
        src/portable/synopsys/dwc2/dwc2_common.c
    INCLUDE_DIRS
        src
        include
    PRIV_REQUIRES
        esp_mm
)

target_compile_definitions(${COMPONENT_LIB} PUBLIC
    CFG_TUSB_MCU=OPT_MCU_ESP32P4
    CFG_TUSB_OS=OPT_OS_FREERTOS
    BOARD_TUH_RHPORT=1
    BOARD_TUH_MAX_SPEED=OPT_MODE_HIGH_SPEED
    CFG_TUH_MEM_ALIGN=__attribute__\(\(aligned\(64\)\)\)
    CFG_TUD_MEM_ALIGN=__attribute__\(\(aligned\(64\)\)\)
)
