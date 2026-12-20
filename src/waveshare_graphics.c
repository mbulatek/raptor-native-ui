#include "raptor_ui/waveshare_shim.h"
#include "GUI_Paint.h"
#include <string.h>

static const waveshare_display_descriptor_t g_displays[] = {
    {"oled_0in91", 128, 32, 2, 0},
    {"oled_1in3", 64, 128, 2, 90},
    {"oled_1in32", 128, 96, 16, 0},
    {"oled_1in5", 128, 128, 16, 0},
    {"oled_1in5_b", 128, 128, 2, 0},
    {"oled_1in51", 64, 128, 16, 0},
    {"oled_1in54", 64, 128, 16, 0},
    {"oled_2in42", 64, 128, 2, 270},
};

static const waveshare_display_descriptor_t* lookup(const char* model_key) {
    size_t count = sizeof(g_displays) / sizeof(g_displays[0]);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(g_displays[i].model_key, model_key) == 0) {
            return &g_displays[i];
        }
    }
    return NULL;
}

const waveshare_display_descriptor_t* waveshare_display_get_descriptor(const char* model_key) {
    return lookup(model_key);
}

void waveshare_display_prepare_frame(const char* model_key, uint8_t* image, uint16_t rotation) {
    const waveshare_display_descriptor_t* descriptor = lookup(model_key);
    if (descriptor == NULL) {
        return;
    }

    const uint16_t effective_rotation = rotation == 0 ? descriptor->rotation : rotation;
    Paint_NewImage(image, descriptor->width, descriptor->height, effective_rotation, BLACK);
    Paint_SetScale(descriptor->scale);
    Paint_SelectImage(image);
    Paint_Clear(BLACK);
}

void waveshare_display_draw_status(const char* title, const char* line1, const char* line2, const char* line3) {
    Paint_DrawString_EN(4, 4, title, &Font16, WHITE, BLACK);
    Paint_DrawLine(0, 22, Paint.Width - 1, 22, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);
    Paint_DrawString_EN(4, 28, line1, &Font12, WHITE, BLACK);
    Paint_DrawString_EN(4, 46, line2, &Font12, WHITE, BLACK);
    Paint_DrawString_EN(4, 64, line3, &Font12, WHITE, BLACK);
}

