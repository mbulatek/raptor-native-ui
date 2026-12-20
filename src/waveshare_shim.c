#include "raptor_ui/waveshare_shim.h"

#include "DEV_Config.h"
#include "GUI_Paint.h"
#include "OLED_0in91.h"
#include "OLED_1in3.h"
#include "OLED_1in32.h"
#include "OLED_1in5.h"
#include "OLED_1in5_b.h"
#include "OLED_1in51.h"
#include "OLED_1in54.h"
#include "OLED_2in42.h"

#include <string.h>

static int ensure_module_ready(void) {
    /* Vendor API returns 0 on success, non-zero on failure. We must not ignore
       failures, otherwise OLED init/clear/display may run with half-initialized
       GPIO/SPI and crash. */
    return DEV_ModuleInit() == 0 ? 0 : -1;
}

void waveshare_display_set_hardware_config(const waveshare_hardware_config_t* config) {
    waveshare_dev_hardware_config_t hw = {
        .gpiochip = 0,
        .spi_device = 0,
        .spi_channel = 0,
        .spi_speed_hz = 10000000,
        .spi_flags = 0,
        .cs_gpio = 8,
        .reset_gpio = 27,
        .dc_gpio = 25,
    };

    if (config != NULL) {
        hw.gpiochip = config->gpiochip;
        hw.spi_device = config->spi_device;
        hw.spi_channel = config->spi_channel;
        hw.spi_speed_hz = config->spi_speed_hz;
        hw.spi_flags = config->spi_flags;
        hw.cs_gpio = config->cs_gpio;
        hw.reset_gpio = config->reset_gpio;
        hw.dc_gpio = config->dc_gpio;
    }

    waveshare_dev_config_set_hardware(&hw);
}

int waveshare_display_initialize(const char* model_key) {
    if (ensure_module_ready() != 0) {
        return -1;
    }

    if (strcmp(model_key, "oled_0in91") == 0) {
        OLED_0in91_Init();
    } else if (strcmp(model_key, "oled_1in3") == 0) {
        OLED_1IN3_Init();
    } else if (strcmp(model_key, "oled_1in32") == 0) {
        OLED_1in32_Init();
    } else if (strcmp(model_key, "oled_1in5") == 0) {
        OLED_1in5_Init();
    } else if (strcmp(model_key, "oled_1in5_b") == 0) {
        OLED_1in5_B_Init();
    } else if (strcmp(model_key, "oled_1in51") == 0) {
        OLED_1in51_Init();
    } else if (strcmp(model_key, "oled_1in54") == 0) {
        OLED_1in54_Init();
    } else if (strcmp(model_key, "oled_2in42") == 0) {
        OLED_2in42_Init();
    } else {
        return -1;
    }

    return 0;
}

void waveshare_display_clear_panel(const char* model_key) {
    if (ensure_module_ready() != 0) {
        return;
    }
    if (strcmp(model_key, "oled_0in91") == 0) {
        OLED_0in91_Clear();
    } else if (strcmp(model_key, "oled_1in3") == 0) {
        OLED_1IN3_Clear();
    } else if (strcmp(model_key, "oled_1in32") == 0) {
        OLED_1in32_Clear();
    } else if (strcmp(model_key, "oled_1in5") == 0) {
        OLED_1in5_Clear();
    } else if (strcmp(model_key, "oled_1in5_b") == 0) {
        OLED_1in5_B_Clear();
    } else if (strcmp(model_key, "oled_1in51") == 0) {
        OLED_1in51_Clear();
    } else if (strcmp(model_key, "oled_1in54") == 0) {
        OLED_1in54_Clear();
    } else if (strcmp(model_key, "oled_2in42") == 0) {
        OLED_2in42_Clear();
    }
}

void waveshare_display_present(const char* model_key, uint8_t* image) {
    if (ensure_module_ready() != 0) {
        return;
    }
    if (strcmp(model_key, "oled_0in91") == 0) {
        OLED_0in91_Display(image);
    } else if (strcmp(model_key, "oled_1in3") == 0) {
        OLED_1IN3_Display(image);
    } else if (strcmp(model_key, "oled_1in32") == 0) {
        OLED_1in32_Display(image);
    } else if (strcmp(model_key, "oled_1in5") == 0) {
        OLED_1in5_Display(image);
    } else if (strcmp(model_key, "oled_1in5_b") == 0) {
        OLED_1in5_B_Display(image);
    } else if (strcmp(model_key, "oled_1in51") == 0) {
        OLED_1in51_Display(image);
    } else if (strcmp(model_key, "oled_1in54") == 0) {
        OLED_1in54_Display(image);
    } else if (strcmp(model_key, "oled_2in42") == 0) {
        OLED_2in42_Display(image);
    }
}
