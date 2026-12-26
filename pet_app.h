#pragma once
#include <furi.h>
#include <gui/gui.h>
#include <gui/scene_manager.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_input.h>
#include <gui/modules/widget.h>
#include <notification/notification.h>
#include "pet_reader.h"
#include "pet_signal.h"
#include "pet_store.h"
typedef enum { PetSceneDisclaimer, PetScenePets, PetSceneName, PetSceneSpecies, PetSceneScan, PetSceneUnknownChip, PetScenePairConfirm, PetScenePetMenu, PetSceneReading, PetSceneHistorySummary, PetSceneHistoryList, PetSceneHistoryDetail, PetSceneEdit, PetSceneDeleteConfirm, PetSceneError, PetSceneCount } PetScene;
typedef enum { PetModeAdd, PetModeRename, PetModeSpecies, PetModeMeasure } PetMode;
typedef enum { PetPendingNone, PetPendingReady, PetPendingSaving, PetPendingSaved, PetPendingUncertain } PetPending;
typedef enum { PetRetryNone, PetRetryInit, PetRetryAccept, PetRetryCreate, PetRetryUpdate, PetRetryAppend, PetRetryDelete, PetRetryScene } PetRetry;
enum { PetViewMenu, PetViewInput, PetViewWidget };
typedef struct {
    Gui* gui;
    Storage* storage;
    NotificationApp* notifications;
    ViewDispatcher* dispatcher;
    SceneManager* scenes;
    Submenu* menu;
    TextInput* input;
    Widget* widget;
    PetReader* reader;
    unsigned scan_level;
    uint8_t beep_age;
    PetScene scene;
    PetMode mode;
    PetProfile selected, draft;
    char edit_name[23];
    bool chip_temperature;
    unsigned disclaimer_page;
    PetProfilePage pets;
    char pet_cursor[17];
    bool pets_previous, pets_has_previous, pets_has_next;
    PetReading reading;
    PetPending pending;
    unsigned saved_ticks;
    PetHistoryParser parser;
    PetHistoryStats stats;
    PetHistoryPage history;
    PetHistoryCursor history_cursor;
    bool history_has_cursor, history_previous, history_has_newer, history_has_older;
    size_t detail_index;
    bool history_clock_valid;
    char error[192];
    PetScene error_back, error_retry_scene;
    PetRetry retry;
    char text[256];
} PetApp;
