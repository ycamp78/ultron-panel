# altheon_ui

LVGL interface for the 480×480 panel. Shows Altheon's avatar (skin-colored), persona name, status (listening/thinking/speaking), the conversation line, and a full-screen emergency overlay with a countdown arc and a big **Cancel** button wired to `altheon_emergency_cancel()`.

Built for **LVGL v8**. Panel/touch bring-up (ST7701S RGB + GT911 on the typical 86-box) is your BSP — this component assumes `lv_init()` and the display/touch driver are already set up.

## Thread-safety

LVGL is single-threaded. All `altheon_ui_*` setters are safe to call from any task — they enqueue. Apply them on the LVGL thread:

```c
// in your LVGL task loop:
lv_timer_handler();
altheon_ui_tick();     // drains queued UI updates
vTaskDelay(pdMS_TO_TICKS(5));
```

## Wiring to the other components

```c
altheon_ui_init();

// persona skin/name -> UI  (adapter in your apply_style hook):
void my_apply_style(const altheon_persona_style_t *s, void *ctx) {
    altheon_ui_set_skin(s->skin_key);
    altheon_ui_set_persona_name(s->display_name);
}

// emergency phase -> UI  (adapter in the emergency ui_update hook):
void my_ui_update(const char *phase, int secs, void *ctx) {
    altheon_ui_emergency(phase, secs);
}

// agent state -> UI:
void my_on_state(const char *state, void *ctx) {
    if (!strcmp(state,"thinking")) altheon_ui_set_status(ALTHEON_UI_THINKING);
    else if (!strcmp(state,"speaking")) altheon_ui_set_status(ALTHEON_UI_SPEAKING);
    else altheon_ui_set_status(ALTHEON_UI_IDLE);
}
```

## Skins

Skin keys map to accent colors: `sentinel_blue` (blue), `amber_override` (yellow), `buddy_cyan` (teal), anything with `red`. Swap the avatar blob for your own art/animation; the color theming carries through name, arc, and avatar.
