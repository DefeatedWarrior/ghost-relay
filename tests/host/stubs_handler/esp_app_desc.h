/* Host stub: the app description dmx_handler.c reads for its RDM version label */
#pragma once
typedef struct { char version[32]; } esp_app_desc_t;
static inline const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = { "0.1.0-host" };
    return &d;
}
