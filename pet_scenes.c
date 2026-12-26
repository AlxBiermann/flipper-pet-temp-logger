#include "pet_scenes.h"
#include "pet_fdxb.h"
#include "pet_temperature.h"
#include <datetime/datetime.h>
#include <notification/notification_messages.h>
#include <stdio.h>
#include <string.h>

static const NotificationSequence scan_color_cyan = {&message_blink_set_color_cyan, NULL};
static const NotificationSequence scan_color_yellow = {&message_blink_set_color_yellow, NULL};
static const NotificationSequence scan_color_green = {&message_blink_set_color_green, NULL};

/* The speaker cubes the volume, so 0.2 is its shortest pulse: the quietest tone
 * it can play. The volume setting and silent mode still apply. */
static const NotificationMessage beep_on = {
    .type = NotificationMessageTypeSoundOn,
    .data.sound = {.frequency = 1000.0f, .volume = 0.2f},
};
static const NotificationMessage beep_length = {
    .type = NotificationMessageTypeDelay,
    .data.delay.length = 15,
};
static const NotificationSequence scan_beep = {&beep_on, &beep_length, &message_sound_off, NULL};
/* Ticks of 100 ms between beeps; level 0 is silent. */
static const uint8_t beep_ticks[PET_SIGNAL_MAX + 1] = {0, 10, 7, 5, 3, 2};

enum { EventLeft = 100, EventRight, EventCenter, EventName, EventMeasure, EventAdd, EventPrevious, EventNext };
static void enter(void* context);
static void action(PetApp* app, PetRetry retry);
static void go(PetApp* app, PetScene scene) {
    /* Explicit back routes keep the native scene stack bounded to two entries. */
    scene_manager_search_and_switch_to_another_scene(app->scenes, scene);
}
static void menu_callback(void* context, uint32_t index) {
    PetApp* app = context;
    view_dispatcher_send_custom_event(app->dispatcher, index);
}
static void button_callback(GuiButtonType button, InputType type, void* context) {
    if(type != InputTypeShort) return;
    PetApp* app = context;
    uint32_t event = button == GuiButtonTypeLeft ? EventLeft :
                     button == GuiButtonTypeRight ? EventRight : EventCenter;
    view_dispatcher_send_custom_event(app->dispatcher, event);
}
static void name_callback(void* context) {
    PetApp* app = context;
    view_dispatcher_send_custom_event(app->dispatcher, EventName);
}
static bool name_validator(const char* name, FuriString* error, void* context) {
    UNUSED(context);
    char copy[23];
    if(strlen(name) >= sizeof(copy)) return false;
    strcpy(copy, name);
    if(pet_store_normalize_name(copy)) return true;
    furi_string_set(error, "Name: 1-22 ASCII-Zeichen");
    return false;
}
static void button(PetApp* app, GuiButtonType type, const char* text) {
    widget_add_button_element(app->widget, type, text, button_callback, app);
}
static void line(PetApp* app, uint8_t y, const char* text, Font font) {
    widget_add_string_element(app->widget, 64, y, AlignCenter, AlignBottom, font, text);
}
static void title(PetApp* app, const char* text) {
    widget_add_text_box_element(app->widget, 0, 0, 128, 11, AlignCenter, AlignTop, text, true);
}
static void message(PetApp* app, const char* text) {
    widget_add_text_scroll_element(app->widget, 0, 0, 128, 49, text);
}
static void render_scan(PetApp* app) {
    widget_reset(app->widget);
    title(app, "Chip suchen");
    line(app, 29, "Rueckseite nah", FontSecondary);
    line(app, 41, "am Chip halten", FontSecondary);
    if(app->scan_level) snprintf(app->text, sizeof(app->text), "Signal %u/%u", app->scan_level, PET_SIGNAL_MAX);
    line(app, 57, app->scan_level ? app->text : "Kein Signal", FontSecondary);
}
static void update_scan_signal(PetApp* app) {
    const unsigned level = pet_reader_signal(app->reader);
    if(app->beep_age < UINT8_MAX) ++app->beep_age;
    if(level && app->beep_age >= beep_ticks[level]) {
        notification_message(app->notifications, &scan_beep);
        app->beep_age = 0;
    }
    if(level == app->scan_level) return;
    app->scan_level = level;
    notification_message(app->notifications, level == PET_SIGNAL_MAX ? &scan_color_green :
        level ? &scan_color_yellow : &scan_color_cyan);
    render_scan(app);
}
static void item(PetApp* app, const char* label, uint32_t id) {
    submenu_add_item(app->menu, label, id, menu_callback, app);
}
static void temp_text(char* out, size_t size, int32_t deci, bool unit) {
    int64_t mag = deci;
    if(mag < 0) mag = -mag;
    snprintf(out, size, "%s%ld,%ld%s", deci < 0 ? "-" : "", (long)(mag / 10), (long)(mag % 10), unit ? " C" : "");
}
static const char* status(PetApp* app, int32_t centi) {
    switch(pet_temperature_classify(app->selected.species, centi)) {
    case PetTemperatureLow: return "Niedrig";
    case PetTemperatureHigh: return "Erhoeht";
    default: return "Im Richtbereich";
    }
}
static const char* reference(PetApp* app) {
    return app->selected.species == PetSpeciesCat ? "Richtw. 38,1-39,2 C" : "Richtw. 37,5-39,2 C";
}
static void error_page(PetApp* app, const char* text, PetScene back_scene, PetRetry retry, PetScene retry_scene) {
    snprintf(app->error, sizeof(app->error), "%s", text);
    app->error_back = back_scene;
    app->retry = retry;
    app->error_retry_scene = retry_scene;
    go(app, PetSceneError);
}
static void store_error(PetApp* app, PetStoreResult result, PetScene back_scene, PetRetry retry, PetScene retry_scene) {
    const char* text = result == PetStoreData ? "Datenfehler\nDateien pruefen" :
        result == PetStoreConflict ? "Datenkonflikt\nDateien pruefen" :
        result == PetStoreUncertain ? "Speicherstatus unklar\nVerlauf pruefen" :
        retry == PetRetryInit || retry == PetRetryScene ? "microSD fehlt oder nicht lesbar" : "SD-Schreibfehler";
    error_page(app, text, back_scene, result == PetStoreUncertain ? PetRetryNone : retry, retry_scene);
}
static void first_page(PetApp* app) {
    app->pet_cursor[0] = 0;
    app->pets_previous = false;
}
static void history_row(const PetReading* reading, uint64_t offset, void* context) {
    PetApp* app = context;
    pet_history_stats_add(&app->stats, reading);
    pet_history_page_add(&app->history, reading, offset);
}
static bool load_history(PetApp* app, bool summary) {
    uint32_t now;
    app->history_clock_valid = pet_reader_clock(&now);
    pet_history_stats_init(&app->stats, now);
    if(summary) {
        app->history_has_cursor = false;
        app->history_previous = false;
    }
    pet_history_page_init(&app->history, app->history_previous ? PetHistoryNewer : PetHistoryOlder,
        app->history_has_cursor ? &app->history_cursor : NULL);
    pet_history_parser_init(&app->parser, history_row, app);
    PetStoreResult r = pet_store_history(app->storage, app->selected.chip_id, &app->parser);
    if(r != PetStoreOk && r != PetStoreMissing) {
        store_error(app, r, PetScenePetMenu, PetRetryScene, app->scene);
        return false;
    }
    app->history_has_newer = app->history_previous ? app->history.has_more : app->history_has_cursor;
    app->history_has_older = app->history_previous ? app->history_has_cursor : app->history.has_more;
    return true;
}
static void render_reading(PetApp* app, const PetReading* reading, bool detail) {
    if(detail) {
        DateTime date;
        datetime_timestamp_to_datetime(reading->timestamp, &date);
        snprintf(app->text, sizeof(app->text), "%02u.%02u.%04u %02u:%02u:%02u", date.day, date.month, date.year, date.hour, date.minute, date.second);
        title(app, app->text);
    } else title(app, app->selected.name);
    temp_text(app->text, sizeof(app->text), pet_temperature_display_deci(reading->temperature_centi), true);
    line(app, 27, app->text, FontPrimary);
    line(app, 39, status(app, reading->temperature_centi), FontSecondary);
    line(app, 49, reference(app), FontSecondary);
    if(!detail) {
        button(app, GuiButtonTypeLeft, "Verwerfen");
        button(app, GuiButtonTypeRight, "Speichern");
    }
}
static void enter(void* context) {
    PetApp* app = context;
    app->scene = scene_manager_get_current_scene(app->scenes);
    widget_reset(app->widget);
    submenu_reset(app->menu);
    switch(app->scene) {
    case PetSceneDisclaimer:
        message(app, app->disclaimer_page == 0 ?
            "Chipwerte koennen von der Koerpertemperatur abweichen. Sie ersetzen kein diagnostisches Thermometer." :
            "Die Einschaetzung vergleicht mit rektalen Richtwerten fuer erwachsene Hunde/Katzen. Keine Fieberdiagnose. Bei Beschwerden tierarztlich abklaeren.");
        button(app, GuiButtonTypeRight, app->disclaimer_page == 0 ? "Weiter" : "Verstanden");
        break;
    case PetScenePets: {
        PetStoreResult r = pet_store_list(app->storage, app->pet_cursor[0] ? app->pet_cursor : NULL, app->pets_previous, &app->pets);
        if(r != PetStoreOk) { store_error(app, r, PetSceneDisclaimer, PetRetryInit, PetScenePets); return; }
        app->pets_has_previous = app->pets_previous ? app->pets.has_more : app->pet_cursor[0] != 0;
        app->pets_has_next = app->pets_previous ? app->pet_cursor[0] != 0 : app->pets.has_more;
        submenu_set_header(app->menu, app->pets.count ? "Tiere" : "Noch keine Tiere");
        item(app, "Neue Messung", EventMeasure);
        for(size_t i = 0; i < app->pets.count; ++i) item(app, app->pets.items[i].name, i);
        if(app->pets_has_previous) item(app, "Vorherige", EventPrevious);
        if(app->pets_has_next) item(app, "Weitere", EventNext);
        item(app, "Tier hinzufuegen", EventAdd);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewMenu);
        return;
    }
    case PetSceneName:
        text_input_set_header_text(app->input, "Name");
        text_input_set_result_callback(app->input, name_callback, app, app->edit_name, sizeof(app->edit_name), false);
        text_input_set_minimum_length(app->input, 1);
        text_input_set_validator(app->input, name_validator, app);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewInput);
        return;
    case PetSceneSpecies:
        submenu_set_header(app->menu, "Tierart");
        item(app, "Hund", 0); item(app, "Katze", 1);
        submenu_set_selected_item(app->menu, app->draft.species == PetSpeciesCat ? 1 : 0);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewMenu);
        return;
    case PetSceneScan:
        app->scan_level = 0;
        app->beep_age = UINT8_MAX; /* The first signal beeps at once. */
        render_scan(app);
        pet_reader_start(app->reader);
        notification_message(app->notifications, &sequence_blink_start_cyan);
        break;
    case PetSceneUnknownChip:
        snprintf(app->text, sizeof(app->text), "Unbekannter Chip\n%s\nTier anlegen?", app->draft.chip_id);
        message(app, app->text);
        button(app, GuiButtonTypeLeft, "Abbrechen"); button(app, GuiButtonTypeRight, "Anlegen");
        break;
    case PetScenePairConfirm:
        snprintf(app->text, sizeof(app->text), "%s\n%s\n%s\n%s", app->draft.name,
            app->draft.species == PetSpeciesCat ? "Katze" : "Hund", app->draft.chip_id,
            app->chip_temperature ? "Zuordnung bestaetigen?" : "Chip ohne Temperatur");
        message(app, app->text);
        button(app, GuiButtonTypeLeft, "Abbrechen"); button(app, GuiButtonTypeRight, "Anlegen");
        break;
    case PetScenePetMenu:
        submenu_set_header(app->menu, app->selected.name);
        item(app, "Verlauf", 0); item(app, "Bearbeiten", 1);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewMenu);
        return;
    case PetSceneReading:
        if(app->pending == PetPendingSaved) {
            snprintf(app->text, sizeof(app->text), "Gespeichert\n%s", app->selected.name);
            message(app, app->text);
        } else render_reading(app, &app->reading, false);
        break;
    case PetSceneHistorySummary: {
        if(!load_history(app, true)) return;
        int32_t mean;
        if(app->history_clock_valid && pet_history_stats_mean_deci(&app->stats, &mean)) {
            char avg[24], low[24], high[24];
            temp_text(avg, sizeof(avg), mean, true);
            temp_text(low, sizeof(low), pet_temperature_display_deci(app->stats.min_centi), false);
            temp_text(high, sizeof(high), pet_temperature_display_deci(app->stats.max_centi), false);
            snprintf(app->text, sizeof(app->text),
                "Letzte 7 Tage\nMittel %s\nMin %s / Max %s\nAnzahl %llu%s%s",
                avg, low, high, (unsigned long long)app->stats.count,
                app->parser.data_error || app->parser.incomplete_tail || app->stats.overflow ? "\nDatenfehler" : "",
                app->stats.has_future ? "\nUhrzeit pruefen" : "");
        } else {
            snprintf(app->text, sizeof(app->text), "Letzte 7 Tage\n%s%s%s",
                app->history_clock_valid ? "Keine Messungen" : "Uhrzeit pruefen",
                app->parser.data_error || app->parser.incomplete_tail || app->stats.overflow ? "\nDatenfehler" : "",
                app->history_clock_valid && app->stats.has_future ? "\nUhrzeit pruefen" : "");
        }
        message(app, app->text);
        button(app, GuiButtonTypeRight, "Liste");
        break;
    }
    case PetSceneHistoryList:
        if(!load_history(app, false)) return;
        submenu_set_header(app->menu, app->history.count ? "Messungen" : "Keine Messungen");
        for(size_t i = 0; i < app->history.count; ++i) {
            DateTime date; char temp[24];
            const PetReading* r = &app->history.items[i].reading;
            datetime_timestamp_to_datetime(r->timestamp, &date);
            temp_text(temp, sizeof(temp), pet_temperature_display_deci(r->temperature_centi), false);
            snprintf(app->text, sizeof(app->text), "%02u.%02u %02u:%02u %s", date.day, date.month, date.hour, date.minute, temp);
            item(app, app->text, i);
        }
        if(app->history_has_newer) item(app, "Neuere", EventPrevious);
        if(app->history_has_older) item(app, "Aeltere", EventNext);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewMenu);
        return;
    case PetSceneHistoryDetail:
        render_reading(app, &app->history.items[app->detail_index].reading, true);
        break;
    case PetSceneEdit:
        submenu_set_header(app->menu, "Bearbeiten");
        item(app, "Umbenennen", 0); item(app, "Tierart", 1); item(app, "Tier loeschen", 2);
        view_dispatcher_switch_to_view(app->dispatcher, PetViewMenu);
        return;
    case PetSceneDeleteConfirm:
        message(app, "Tier und alle Messungen loeschen?");
        button(app, GuiButtonTypeCenter, "Abbrechen"); button(app, GuiButtonTypeRight, "Loeschen");
        break;
    case PetSceneError:
        message(app, app->error);
        if(app->retry != PetRetryNone) button(app, GuiButtonTypeRight, "Erneut");
        button(app, GuiButtonTypeLeft, app->error_back == PetSceneDisclaimer ? "Beenden" : "Zurueck");
        break;
    default: break;
    }
    view_dispatcher_switch_to_view(app->dispatcher, PetViewWidget);
}
static void action(PetApp* app, PetRetry retry) {
    PetStoreResult result;
    switch(retry) {
    case PetRetryInit: {
        bool accepted = false;
        result = pet_store_init(app->storage, &accepted);
        if(result != PetStoreOk) { store_error(app, result, PetSceneDisclaimer, retry, PetSceneDisclaimer); return; }
        first_page(app);
        app->disclaimer_page = 0;
        go(app, accepted ? PetScenePets : PetSceneDisclaimer);
        return;
    }
    case PetRetryAccept:
        result = pet_store_accept(app->storage);
        if(result == PetStoreOk) { first_page(app); go(app, PetScenePets); return; }
        store_error(app, result, PetSceneDisclaimer, retry, PetSceneDisclaimer);
        return;
    case PetRetryCreate:
        result = pet_store_create(app->storage, &app->draft);
        if(result == PetStoreOk) {
            app->selected = app->draft; first_page(app);
            /* The scan that found this unknown chip is still waiting to be saved. */
            go(app, app->pending == PetPendingReady ? PetSceneReading : PetScenePetMenu); return;
        }
        store_error(app, result, PetScenePairConfirm, retry, PetScenePairConfirm);
        return;
    case PetRetryUpdate:
        result = pet_store_update(app->storage, &app->draft);
        if(result == PetStoreOk) { app->selected = app->draft; go(app, PetSceneEdit); return; }
        store_error(app, result, PetSceneEdit, retry, PetSceneEdit);
        return;
    case PetRetryAppend:
        if(app->pending != PetPendingReady) return;
        app->pending = PetPendingSaving;
        result = pet_store_append(app->storage, app->selected.chip_id, &app->reading);
        if(result == PetStoreOk) {
            app->pending = PetPendingSaved; app->saved_ticks = 0; go(app, PetSceneReading); return;
        }
        app->pending = result == PetStoreUncertain ? PetPendingUncertain : PetPendingReady;
        store_error(app, result, result == PetStoreUncertain ? PetScenePetMenu : PetSceneReading, retry, PetSceneReading);
        return;
    case PetRetryDelete:
        result = pet_store_delete(app->storage, app->selected.chip_id);
        if(result == PetStoreOk) { first_page(app); go(app, PetScenePets); return; }
        /* A durable tombstone may already hide the pet. Do not return to its menu. */
        store_error(app, result, PetScenePets, retry, PetScenePets);
        return;
    case PetRetryScene: go(app, app->error_retry_scene); return;
    default: return;
    }
}
static void scan_done(PetApp* app, const PetReadResult* result) {
    const bool add = app->mode == PetModeAdd;
    const PetScene origin = add ? PetSceneSpecies : PetScenePets;
    PetChipData chip;
    if(!result->data_valid || !pet_fdxb_decode(result->data, sizeof(result->data), &chip)) {
        error_page(app, "RFID-Datenfehler", origin, PetRetryScene, PetSceneScan); return;
    }
    char id[17];
    snprintf(id, sizeof(id), "%03u%012llu", (unsigned)(chip.country & 0x3ffU),
        (unsigned long long)(chip.national & 0x3fffffffffULL));
    PetProfile found;
    PetStoreResult r = pet_store_get(app->storage, id, &found);
    if(r != PetStoreOk && r != PetStoreMissing) { store_error(app, r, origin, PetRetryScene, PetSceneScan); return; }
    if(add && r == PetStoreOk) {
        snprintf(app->text, sizeof(app->text), "Chip bereits zugeordnet\n%s", found.name);
        error_page(app, app->text, origin, PetRetryScene, PetSceneScan); return;
    }
    if(!add) {
        if(r == PetStoreOk && !chip.has_temperature) {
            snprintf(app->text, sizeof(app->text), "%s\nKeine Temperaturdaten", found.name);
            error_page(app, app->text, origin, PetRetryScene, PetSceneScan); return;
        }
        if(!result->clock_valid) { error_page(app, "Datum/Uhrzeit am Flipper einstellen", origin, PetRetryScene, PetSceneScan); return; }
        if(chip.has_temperature) {
            app->reading = (PetReading){result->timestamp, chip.temperature_centi};
            app->pending = PetPendingReady;
        }
        if(r == PetStoreOk) { app->selected = found; go(app, PetSceneReading); return; }
        memset(&app->draft, 0, sizeof(app->draft));
    }
    strcpy(app->draft.chip_id, id); app->chip_temperature = chip.has_temperature;
    go(app, add ? PetScenePairConfirm : PetSceneUnknownChip);
}
static void back_route(PetApp* app) {
    switch(app->scene) {
    case PetSceneDisclaimer: case PetScenePets: view_dispatcher_stop(app->dispatcher); break;
    case PetSceneName: go(app, app->mode == PetModeAdd ? PetScenePets : PetSceneEdit); break;
    case PetSceneSpecies: go(app, app->mode == PetModeAdd ? PetSceneName : PetSceneEdit); break;
    case PetSceneScan: go(app, app->mode == PetModeAdd ? PetSceneSpecies : PetScenePets); break;
    case PetScenePairConfirm: go(app, PetSceneSpecies); break;
    case PetSceneUnknownChip: case PetScenePetMenu: go(app, PetScenePets); break;
    case PetSceneReading: app->pending = PetPendingNone; go(app, PetScenePets); break;
    case PetSceneHistorySummary: case PetSceneEdit: go(app, PetScenePetMenu); break;
    case PetSceneHistoryList: go(app, PetSceneHistorySummary); break;
    case PetSceneHistoryDetail: go(app, PetSceneHistoryList); break;
    case PetSceneDeleteConfirm: go(app, PetSceneEdit); break;
    case PetSceneError:
        if(app->error_back == PetSceneDisclaimer) view_dispatcher_stop(app->dispatcher);
        else go(app, app->error_back);
        break;
    default: break;
    }
}
static bool event(void* context, SceneManagerEvent ev) {
    PetApp* app = context;
    if(ev.type == SceneManagerEventTypeBack) { back_route(app); return true; }
    if(ev.type == SceneManagerEventTypeTick) {
        if(app->scene == PetSceneScan) {
            PetReadResult result;
            if(pet_reader_poll(app->reader, &result)) {
                /* A strong chip can finish before the first level was sampled. */
                notification_message(app->notifications, &scan_beep);
                scan_done(app, &result);
            } else update_scan_signal(app);
        }
        else if(app->scene == PetSceneReading && app->pending == PetPendingSaved && ++app->saved_ticks >= 8) back_route(app);
        return true;
    }
    if(ev.type != SceneManagerEventTypeCustom) return false;
    const uint32_t e = ev.event;
    switch(app->scene) {
    case PetSceneDisclaimer:
        if(e == EventRight) { if(app->disclaimer_page == 0) { app->disclaimer_page = 1; enter(app); } else action(app, PetRetryAccept); }
        break;
    case PetScenePets:
        if(e < app->pets.count) { app->selected = app->pets.items[e]; go(app, PetScenePetMenu); }
        else if(e == EventMeasure) { app->mode = PetModeMeasure; app->pending = PetPendingNone; go(app, PetSceneScan); }
        else if(e == EventAdd) {
            app->mode = PetModeAdd; app->pending = PetPendingNone;
            memset(&app->draft, 0, sizeof(app->draft)); app->edit_name[0] = 0; go(app, PetSceneName);
        }
        else if((e == EventNext || e == EventPrevious) && app->pets.count) {
            strcpy(app->pet_cursor, app->pets.items[e == EventPrevious ? 0 : app->pets.count - 1].chip_id);
            app->pets_previous = e == EventPrevious; go(app, PetScenePets);
        }
        break;
    case PetSceneName:
        if(e == EventName && pet_store_normalize_name(app->edit_name)) {
            strcpy(app->draft.name, app->edit_name);
            if(app->mode == PetModeAdd) go(app, PetSceneSpecies); else action(app, PetRetryUpdate);
        }
        break;
    case PetSceneSpecies:
        if(e <= 1) {
            app->draft.species = e == 0 ? PetSpeciesDog : PetSpeciesCat;
            if(app->mode != PetModeAdd) action(app, PetRetryUpdate);
            else go(app, app->draft.chip_id[0] ? PetScenePairConfirm : PetSceneScan);
        }
        break;
    case PetSceneUnknownChip:
        if(e == EventRight) { app->mode = PetModeAdd; app->edit_name[0] = 0; go(app, PetSceneName); }
        else if(e == EventLeft) back_route(app);
        break;
    case PetScenePairConfirm:
        if(e == EventRight) action(app, PetRetryCreate);
        else if(e == EventLeft) { first_page(app); go(app, PetScenePets); }
        break;
    case PetScenePetMenu:
        if(e == 0) go(app, PetSceneHistorySummary);
        else if(e == 1) go(app, PetSceneEdit);
        break;
    case PetSceneReading:
        if(app->pending == PetPendingReady) { if(e == EventRight) action(app, PetRetryAppend); else if(e == EventLeft) back_route(app); }
        break;
    case PetSceneHistorySummary: if(e == EventRight) go(app, PetSceneHistoryList); break;
    case PetSceneHistoryList:
        if(e < app->history.count) { app->detail_index = e; go(app, PetSceneHistoryDetail); }
        else if((e == EventPrevious || e == EventNext) && app->history.count) {
            app->history_cursor = pet_history_entry_cursor(&app->history.items[e == EventPrevious ? 0 : app->history.count - 1]);
            app->history_has_cursor = true; app->history_previous = e == EventPrevious; go(app, PetSceneHistoryList);
        }
        break;
    case PetSceneEdit:
        app->draft = app->selected;
        if(e == 0) { app->mode = PetModeRename; strcpy(app->edit_name, app->selected.name); go(app, PetSceneName); }
        else if(e == 1) { app->mode = PetModeSpecies; go(app, PetSceneSpecies); }
        else if(e == 2) go(app, PetSceneDeleteConfirm);
        break;
    case PetSceneDeleteConfirm:
        if(e == EventRight) action(app, PetRetryDelete);
        else if(e == EventCenter || e == EventLeft) go(app, PetSceneEdit);
        break;
    case PetSceneError:
        if(e == EventRight) action(app, app->retry);
        else if(e == EventLeft) back_route(app);
        break;
    default: break;
    }
    return true;
}
static void exit_scene(void* context) {
    PetApp* app = context;
    if(app->scene == PetSceneScan) {
        pet_reader_cancel(app->reader);
        /* Also runs when the dispatcher exits while a scan is active. */
        notification_message_block(app->notifications, &sequence_blink_stop);
    }
    if(app->scene == PetSceneName) text_input_reset(app->input);
    submenu_reset(app->menu);
    widget_reset(app->widget);
}
#define HANDLERS(fn) {fn, fn, fn, fn, fn, fn, fn, fn, fn, fn, fn, fn, fn, fn, fn}
static const AppSceneOnEnterCallback enters[PetSceneCount] = HANDLERS(enter);
static const AppSceneOnEventCallback events[PetSceneCount] = HANDLERS(event);
static const AppSceneOnExitCallback exits[PetSceneCount] = HANDLERS(exit_scene);
const SceneManagerHandlers pet_scene_handlers = {enters, events, exits, PetSceneCount};
void pet_scenes_start(PetApp* app) {
    scene_manager_next_scene(app->scenes, PetSceneDisclaimer);
    action(app, PetRetryInit);
}
