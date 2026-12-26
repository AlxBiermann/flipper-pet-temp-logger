#include "pet_scenes.h"
#include <stdlib.h>

static bool custom(void* context, uint32_t event) {
    PetApp* app = context;
    return scene_manager_handle_custom_event(app->scenes, event);
}
static bool back(void* context) {
    PetApp* app = context;
    return scene_manager_handle_back_event(app->scenes);
}
static void tick(void* context) {
    PetApp* app = context;
    scene_manager_handle_tick_event(app->scenes);
}
int32_t pet_temp_logger_app(void* context) {
    UNUSED(context);
    PetApp* app = calloc(1, sizeof(PetApp));
    furi_check(app);
    app->gui = furi_record_open(RECORD_GUI);
    app->storage = furi_record_open(RECORD_STORAGE);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);
    app->dispatcher = view_dispatcher_alloc();
    app->scenes = scene_manager_alloc(&pet_scene_handlers, app);
    app->menu = submenu_alloc();
    app->input = text_input_alloc();
    app->widget = widget_alloc();
    app->reader = pet_reader_alloc();
    view_dispatcher_set_event_callback_context(app->dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->dispatcher, custom);
    view_dispatcher_set_navigation_event_callback(app->dispatcher, back);
    view_dispatcher_set_tick_event_callback(app->dispatcher, tick, 100);
    view_dispatcher_add_view(app->dispatcher, PetViewMenu, submenu_get_view(app->menu));
    view_dispatcher_add_view(app->dispatcher, PetViewInput, text_input_get_view(app->input));
    view_dispatcher_add_view(app->dispatcher, PetViewWidget, widget_get_view(app->widget));
    view_dispatcher_attach_to_gui(app->dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    pet_scenes_start(app);
    view_dispatcher_run(app->dispatcher);
    pet_reader_cancel(app->reader);
    /* Back handlers stop the dispatcher, not SceneManager, so exit occurs exactly once here. */
    scene_manager_stop(app->scenes);
    view_dispatcher_remove_view(app->dispatcher, PetViewMenu);
    view_dispatcher_remove_view(app->dispatcher, PetViewInput);
    view_dispatcher_remove_view(app->dispatcher, PetViewWidget);
    pet_reader_free(app->reader);
    widget_free(app->widget);
    text_input_free(app->input);
    submenu_free(app->menu);
    scene_manager_free(app->scenes);
    view_dispatcher_free(app->dispatcher);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_GUI);
    free(app);
    return 0;
}
