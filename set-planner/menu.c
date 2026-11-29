/* SPDX-License-Identifier: GPL-3.0-only */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { COL_HEADER = 36, PREVIEW_ROWS = 1 };
enum { SETUP_TRACKS, SETUP_DESTINATION, SETUP_PREVIEW, SETUP_REFRESH, SETUP_ROWS };
static const int tempo_limits[] = {18, 4, 8, 12};

void sp_open_page(SpRuntime *runtime, enum SpPage page)
{
    sp_reset_drag(runtime);
    runtime->page = page;
    runtime->cursor = 0;
    runtime->top = 0;
    runtime->compare = false;
    runtime->chart_detail = false;
    runtime->chart_first = 0;
    runtime->track_hint = NULL;
}

static int energy_rows(SpEnergyChoice choice)
{
    switch (choice.mode) {
    case SP_FULL: return 1;
    case SP_PHRASE: return 3;
    default: return 2;
    }
}

static int setup_action(const SpRuntime *r, int index)
{
    return index >= SETUP_DESTINATION && !sp_has_destination(r) ? index + 1 : index;
}

static int item_count(const SpRuntime *runtime)
{
    int count = (int)runtime->model.source.identity.total;
    switch (runtime->page) {
    case SP_SETTINGS: return 5;
    case SP_SETUP: return SETUP_ROWS - !sp_has_destination(runtime);
    case SP_NOTICE: return 0;
    case SP_TRACKS: return count;
    case SP_ORDER: return count + PREVIEW_ROWS;
    case SP_ENERGY: return energy_rows(runtime->energy_choice);
    case SP_DESTINATION: return runtime->model.folders.count + 1;
    }
    return 0;
}

static const char *page_title(enum SpPage page)
{
    static const char *const titles[] = {"Set Planner settings", "Plan set",
        "Track setup", "Set preview", "Energy source", "Set Planner", "Destination"};
    return titles[page];
}

static const char *energy_title(enum SpEnergy energy)
{
    static const char *const titles[] = {"No energy", "Full track", "One phrase", "All of a type"};
    return titles[energy];
}

static const char *phrase_title(enum az_phrase_kind kind)
{
    static const char *const names[] = {"Unclassified", "Intro", "Build", "Break",
        "Chorus", "Outro", "Verse", "Bridge"};
    return names[kind];
}

static const char *occurrence_title(enum SpOccurrence occurrence)
{
    static const char *const names[] = {"First", "Middle", "Last"};
    return names[occurrence];
}

typedef struct { const char *label, *value; } SettingRow;

const char *sp_display_title(const SpTrack *track)
{
    return *track->title ? track->title : "(Untitled track)";
}

static const char *endpoint(const SpModel *model, int index)
{
    return index < 0 ? "Automatic" : sp_display_title(&model->tracks[index]);
}

static const char *toggle_label(bool enabled)
{
    return enabled ? "On" : "Off";
}

static void energy_summary(SpEnergyChoice choice, char *text, size_t size)
{
    switch (choice.mode) {
    case SP_FULL: snprintf(text, size, "Full track"); break;
    case SP_PHRASE:
        snprintf(text, size, "%s %s", occurrence_title(choice.occurrence), phrase_title(choice.kind));
        break;
    default: snprintf(text, size, "All of a type: %s", phrase_title(choice.kind)); break;
    }
}

static SettingRow setting_row(const SpRuntime *runtime, int index, char *text, size_t size)
{
    const SpOptions *options = &runtime->options;
    switch (index) {
    case 0:
        energy_summary(runtime->energy_choice, text, size);
        return (SettingRow){"Energy source", text};
    case 1: return (SettingRow){"Energy curve", sp_curve_names[options->curve]};
    case 2:
        snprintf(text, size, "%.0f BPM", options->max_bpm);
        return (SettingRow){"Tempo jump warning", text};
    case 3: return (SettingRow){"Half / double tempo", toggle_label(options->halftime)};
    default: return (SettingRow){"Use track duration", toggle_label(options->time_aware)};
    }
}

static SettingRow row_content(const SpRuntime *runtime, int index, char *text, size_t size)
{
    const SpModel *model = &runtime->model;
    SpEnergyChoice choice = runtime->energy_choice;
    if (runtime->page == SP_SETTINGS)
        return setting_row(runtime, index, text, size);
    if (runtime->page == SP_ENERGY) {
        SettingRow rows[] = {{"Mode", energy_title(choice.mode)}, {"Phrase type", phrase_title(choice.kind)},
            {"Occurrence", occurrence_title(choice.occurrence)}};
        return rows[index];
    }
    switch (setup_action(runtime, index)) {
    case SETUP_TRACKS: {
        int count = model->setup.sequence_count;
        snprintf(text, size, "%d %s", count, count == 1 ? "sequence" : "sequences");
        return (SettingRow){"Track setup", text};
    }
    case SETUP_DESTINATION:
        return (SettingRow){"Destination", model->destination.id ? model->destination.path : "Original playlist"};
    case SETUP_PREVIEW: return (SettingRow){"Preview set", ""};
    default: return (SettingRow){"Refresh analysis and preview", ""};
    }
}

static const char *status_text(const SpRuntime *runtime)
{
    static const struct { int status; const char *message; } messages[] = {
        {AZ_OK, ""},
        {AZ_CANCELLED, "Cancelled."},
        {AZ_PENDING, "Save is still in progress. Tap Check save status to look again."},
        {AZ_EMPTY, "This playlist is empty."},
        {AZ_STALE, "USB or playlist changed, or the destination folder moved. Reopen the playlist."},
        {AZ_BUSY, "The library is busy. Try again."},
        {AZ_LIMIT, "Playlist exceeds the supported size."},
        {AZ_UNSUPPORTED, "Enable Playlist Editing in Mod Menu to save."}
    };
    if (runtime->sync_failed)
        return runtime->model.destination.id ? "Playlist created. Device Library sync failed."
                                             : "USB order verified. Device Library sync failed.";
    if (runtime->model.copy.outcome == AZ_PLAYLIST_CREATE_UNCERTAIN)
        return "Save could not be verified. Check the destination folder.";
    for (size_t i = 0; i < sizeof messages / sizeof *messages; ++i)
        if (runtime->result == messages[i].status)
            return messages[i].message;
    return "The deck could not complete the request.";
}

static bool busy(const SpRuntime *runtime)
{
    return atomic_load(&runtime->phase) != SP_IDLE;
}

static const char *job_title(enum SpJob job)
{
    switch (job) {
    case SP_LOAD: return "Reading tracks";
    case SP_FOLDERS: return "Reading playlist folders";
    case SP_APPLY: return "Saving playlist order";
    default: return "Preparing the set";
    }
}

uint32_t sp_mix(uint32_t from, uint32_t to, unsigned percent)
{
    uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned lo = (from >> shift) & 255, hi = (to >> shift) & 255;
        result |= ((lo * (100 - percent) + hi * percent) / 100) << shift;
    }
    return result;
}

static Paint palette(SpRuntime *runtime, az_draw *draw)
{
    const az_core_v1 *c = runtime->core;
    uint32_t bg = c->color(AZ_COL_BG), ink = c->color(AZ_COL_TEXT);
    if (c->ui_theme && c->ui_theme() == 0)
        return (Paint){.runtime = runtime, .core = c, .draw = draw, .bg = 0x0e1319,
            .stripe = 0x171f29, .head = 0x1d2732, .rule = 0x33414f, .select = 0x203d4a,
            .text = 0xf0f5f7, .dim = 0x9dabb9, .selected_text = 0xffffff, .action = 0x126479,
            .energy = 0x48dfb6, .target = 0xf0f5f7, .tempo = 0x70baff,
            .good = 0x48dfb6, .warning = 0xffc37a, .clash = 0xff8992};
    bool light = (bg & 255u) > (ink & 255u);
    return (Paint){.runtime = runtime, .core = c, .draw = draw, .bg = bg,
        .stripe = sp_mix(bg, ink, 5), .head = sp_mix(bg, ink, 12), .rule = sp_mix(bg, ink, 19),
        .select = sp_mix(bg, 0x27a6ac, 28), .text = ink, .dim = c->color(AZ_COL_TEXT_DIM),
        .selected_text = ink, .action = 0x126479, .target = ink,
        .energy = light ? 0x126a57 : 0x48dfb6, .tempo = light ? 0x135b9d : 0x70baff,
        .good = light ? 0x126a57 : 0x48dfb6, .warning = light ? 0x874500 : 0xffc37a,
        .clash = light ? 0xa33347 : 0xff8992};
}

void sp_rect(const Paint *p, int x, int y, int w, int h, uint32_t color)
{
    if (w > 0 && h > 0)
        p->core->fill_rect(p->draw, x, y, w, h, color);
}

static void text(const Paint *p, int x, int y, const char *label, int px, uint32_t color)
{
    p->core->draw_text(p->draw, x, y, label, px, color);
}

void sp_line(const Paint *p, int x0, int y0, int x1, int y1, int width, uint32_t color)
{
    if (p->core->draw_line)
        p->core->draw_line(p->draw, x0, y0, x1, y1, width, color);
}

void sp_card(const Paint *p, az_rect box)
{
    sp_rect(p, box.x, box.y, box.w, box.h, p->rule);
    sp_rect(p, box.x + 1, box.y + 1, box.w - 2, box.h - 2, p->stripe);
}

bool sp_contains(az_rect box, int x, int y)
{
    return x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h;
}

bool sp_dashboard(const SpRuntime *r)
{
    return r->area.w >= 1000 && r->area.h >= 570;
}

static uint32_t next_codepoint(const unsigned char **cursor)
{
    unsigned lead = *(*cursor)++;
    if (lead < 0xc2 || lead > 0xf4)
        return lead;
    unsigned remaining = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    uint32_t codepoint = lead & (0x7fu >> (remaining + 1));
    for (unsigned i = 0; i < remaining; ++i) {
        unsigned byte = **cursor;
        if ((byte & 0xc0) != 0x80)
            return '?';
        ++*cursor;
        codepoint = codepoint << 6 | (byte & 0x3f);
    }
    return codepoint;
}

/* The SDK's menu face takes one Latin-1 byte per glyph. */
static char native_glyph(uint32_t codepoint)
{
    if (codepoint < 0x20 || (codepoint >= 0x7f && codepoint < 0xa0))
        return ' ';
    if (codepoint <= 0xff)
        return (char)codepoint;
    static const struct { uint32_t codepoint; char glyph; } conversions[] = {
        {0x2013, '-'}, {0x2014, '-'}, {0x2018, '\''}, {0x2019, '\''},
        {0x201c, '"'}, {0x201d, '"'}, {0x266d, 'b'}, {0x266f, '#'}
    };
    for (size_t i = 0; i < sizeof conversions / sizeof *conversions; ++i)
        if (conversions[i].codepoint == codepoint)
            return conversions[i].glyph;
    return '?';
}

static void native_label(const char *value, char *out, size_t size)
{
    const unsigned char *cursor = (const unsigned char *)value;
    size_t i = 0;
    while (*cursor && i + 1 < size)
        out[i++] = native_glyph(next_codepoint(&cursor));
    out[i] = 0;
}

static void fit_label(const Paint *p, const char *label, int px, int width, char *out, size_t size)
{
    size_t lo = 0, hi = strlen(label);
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        snprintf(out, size, "%.*s...", (int)mid, label);
        if (p->core->text_width(out, px) <= width)
            lo = mid;
        else
            hi = mid - 1;
    }
    snprintf(out, size, "%.*s...", (int)lo, label);
}

void sp_label(const Paint *p, int x, int y, const char *value, int px, int width, uint32_t color)
{
    if (width < 16)
        return;
    char native[256];
    native_label(value, native, sizeof native);
    if (p->core->text_width(native, px) <= width) {
        text(p, x, y, native, px, color);
        return;
    }
    char fitted[260];
    fit_label(p, native, px, width, fitted, sizeof fitted);
    text(p, x, y, fitted, px, color);
}

static bool table_page(enum SpPage page)
{
    return page == SP_ORDER || page == SP_TRACKS;
}

static int row_start(const SpRuntime *runtime)
{
    if (runtime->page == SP_ORDER && runtime->top < PREVIEW_ROWS)
        return PREVIEW_ROWS;
    return runtime->top;
}

static int track_start(const SpRuntime *runtime)
{
    if (runtime->page == SP_SETUP && sp_dashboard(runtime))
        return sp_setup_layout(runtime->area).card.y + 89;
    return runtime->area.y + SP_HEADER + (table_page(runtime->page) ? COL_HEADER : 0);
}

static int x_at(const SpRuntime *runtime, int percentage)
{
    return runtime->area.x + runtime->area.w * percentage / 100;
}

static int save_x(const SpRuntime *runtime)
{
    return x_at(runtime, 82);
}

static az_rect edit_button(const SpRuntime *r)
{
    return (az_rect){save_x(r) - 152, r->area.y + 8, 140, 38};
}

static bool save_has_progress(const SpModel *model)
{
    return model->verified || model->pending_move.outcome != AZ_PLAYLIST_NOT_MOVED ||
        model->copy_receipt || model->copy.outcome != AZ_PLAYLIST_NOT_CREATED;
}

static bool can_edit_curve(const SpRuntime *r)
{
    return sp_dashboard(r) && !save_has_progress(&r->model);
}

static void save_action(const SpModel *model, char *action, size_t size)
{
    if (model->destination.id) {
        snprintf(action, size, "%s", model->copy_receipt ? "Check save status" : "Save new playlist");
        return;
    }
    snprintf(action, size, "%s (%d moves)", save_has_progress(model) ? "Resume saving" : "Save order",
             model->move_count - model->verified);
}

static void draw_save(const Paint *p, az_rect area)
{
    const SpRuntime *runtime = p->runtime;
    const SpModel *model = &runtime->model;
    int x = save_x(runtime), width = area.x + area.w - x - SP_INSET;
    uint32_t color = p->action;
    sp_rect(p, x, area.y + 8, width, 38, color);
    char action[80];
    save_action(model, action, sizeof action);
    int px = p->core->text_width(action, 18) > width - 20 ? 15 : 18;
    sp_label(p, x + 10, area.y + 14, action, px, width - 20, 0xffffff);
    if (runtime->cursor == 0)
        sp_rect(p, x, area.y + 43, width, 3, p->energy);
}

static const char *destination_status(const SpModel *model)
{
    if (model->copy.outcome == AZ_PLAYLIST_CREATED)
        return "New playlist saved";
    if (model->copy.outcome == AZ_PLAYLIST_CREATE_UNCERTAIN)
        return "Check destination";
    return "Reopen playlist to save";
}

static void draw_order_status(const Paint *p, az_rect area)
{
    const SpModel *model = &p->runtime->model;
    if (model->can_resume) {
        draw_save(p, area);
        return;
    }
    int x = save_x(p->runtime);
    char message[80];
    if (model->destination.id) {
        sp_label(p, x, area.y + 14, destination_status(model), 16, area.x + area.w - x - SP_INSET, p->dim);
        return;
    }
    snprintf(message, sizeof message, "%s", model->move_count ? "Reopen playlist to save" : "Order already matches");
    if (model->verified)
        snprintf(message, sizeof message, "%d playlist moves verified", model->verified);
    sp_label(p, x, area.y + 14, message, 16, area.x + area.w - x - SP_INSET, p->dim);
}

static void draw_back(const Paint *p, az_rect area)
{
    int x = area.x + SP_INSET, y = area.y + 7;
    sp_rect(p, x, y, 46, 40, p->head);
    sp_rect(p, x + 13, y + 19, 20, 3, p->text);
    for (int step = 0; step < 9; ++step) {
        sp_rect(p, x + 13 + step, y + 19 - step, 3, 2, p->text);
        sp_rect(p, x + 13 + step, y + 20 + step, 3, 2, p->text);
    }
}

static int preview_actions(const Paint *p, az_rect area)
{
    const SpRuntime *r = p->runtime;
    draw_order_status(p, area);
    if (!can_edit_curve(r))
        return save_x(r) - SP_INSET;
    az_rect edit = edit_button(r);
    sp_rect(p, edit.x, edit.y, edit.w, edit.h, p->head);
    sp_label(p, edit.x + 12, edit.y + 6, "Edit curve", 18, edit.w - 24, p->text);
    return edit.x - SP_INSET;
}

static void draw_header(const Paint *p, bool working)
{
    const SpRuntime *runtime = p->runtime;
    az_rect area = runtime->area;
    bool planner = runtime->planner_open;
    int x = area.x + (planner ? 76 : SP_INSET);
    int right = area.x + area.w - SP_INSET;
    sp_rect(p, area.x, area.y, area.w, SP_HEADER, p->bg);
    sp_rect(p, area.x, area.y + SP_HEADER - 1, area.w, 1, p->rule);
    if (planner)
        draw_back(p, area);
    if (!working && runtime->page == SP_ORDER)
        right = preview_actions(p, area);
    sp_label(p, x, area.y + 9, page_title(runtime->page), 23, right - x, p->text);
    x += planner ? 191 : area.w / 5;
    if (!working && planner)
        sp_label(p, x, area.y + 14, runtime->model.playlist_name, 18, right - x, p->dim);
}

static const int columns[] = {1, 7, 54, 76, 85, 92, 100};

static void column(const Paint *p, int index, int y, const char *value, int px, uint32_t color)
{
    const SpRuntime *runtime = p->runtime;
    int x = x_at(runtime, columns[index]);
    sp_label(p, x + 5, y, value, px, x_at(runtime, columns[index + 1]) - x - 10, color);
}

static void draw_columns(const Paint *p)
{
    const SpRuntime *r = p->runtime;
    int y = r->area.y + SP_HEADER;
    sp_rect(p, r->area.x, y, r->area.w, COL_HEADER, p->head);
    const char *headers[] = {"#", "Track", "Artist", "BPM", "Key",
        r->page == SP_ORDER ? "Energy" : "Status"};
    for (int i = 0; i < 6; ++i) {
        if (i)
            sp_rect(p, x_at(r, columns[i]), y, 1, COL_HEADER, p->rule);
        column(p, i, y + 5, headers[i], 18, p->dim);
    }
}

void sp_energy_value(const SpRuntime *r, const SpInput *input, char *value, size_t size)
{
    if (input->energy == SP_MISSING) {
        snprintf(value, size, "-");
        return;
    }
    bool fallback = input->encoding != AZ_WAVE_PWV7_BANDS || input->energy != r->energy_choice.mode;
    int score = (int)lround(input->score * 100);
    snprintf(value, size, "%d%s", score, fallback ? "*" : "");
}

static void draw_energy(const Paint *p, const SpInput *input, int y, uint32_t color)
{
    char energy[24];
    sp_energy_value(p->runtime, input, energy, sizeof energy);
    column(p, 5, y, energy, 22, color);
}

enum { TEMPO_WARNING_COLOR = 0xffc068, KEY_WARNING_COLOR = 0xff8585 };

static void transition_cell(const Paint *p, int col, int y, const char *value, uint32_t color,
                            const char *warning, uint32_t accent)
{
    if (!*warning) {
        column(p, col, y, value, 22, color);
        return;
    }
    column(p, col, y - 6, value, 20, color);
    column(p, col, y + 17, warning, 14, accent);
}

static SpTransition incoming_transition(const SpRuntime *r, int index, const SpTrack *track)
{
    if (r->page != SP_ORDER || index <= PREVIEW_ROWS)
        return (SpTransition){0};
    int previous = r->model.target[index - PREVIEW_ROWS - 1];
    return sp_transition(&r->model.tracks[previous], track, &r->options);
}

static void draw_track_details(const Paint *p, const SpTrack *track, int index, int y, uint32_t color)
{
    const SpRuntime *r = p->runtime;
    SpTransition incoming = incoming_transition(r, index, track);
    char bpm[24] = "-", jump[32] = "";
    if (track->bpm > 0)
        snprintf(bpm, sizeof bpm, "%.1f", track->bpm);
    if (incoming.tempo_warning)
        snprintf(jump, sizeof jump, "Jump %.1f", incoming.bpm_gap);
    if (incoming.tempo_warning || incoming.key_warning) {
        uint32_t accent = incoming.key_warning ? KEY_WARNING_COLOR : TEMPO_WARNING_COLOR;
        int row_y = y - (r->row_height - 33) / 2;
        sp_rect(p, r->area.x, row_y, 4, r->row_height - 1, accent);
    }
    transition_cell(p, 3, y, bpm, color, jump, TEMPO_WARNING_COLOR);
    transition_cell(p, 4, y, *track->key_text ? track->key_text : "-", color,
                    incoming.key_warning ? "Key clash" : "", KEY_WARNING_COLOR);
}

static void draw_track(const Paint *p, int index, int y, uint32_t color)
{
    const SpRuntime *runtime = p->runtime;
    const SpModel *model = &runtime->model;
    bool preview = runtime->page == SP_ORDER;
    int i = preview ? model->target[index - PREVIEW_ROWS] : model->setup.order[index];
    const SpTrack *track = &model->tracks[i];
    char number[24];
    snprintf(number, sizeof number, "%d", preview ? index : index + 1);
    int row_y = y - (runtime->row_height - 33) / 2;
    sp_draw_sequence_mark(p, i, runtime->area.x + 6, row_y, runtime->row_height);
    column(p, 0, y, number, 22, color);
    column(p, 1, y, sp_display_title(track), 22, color);
    column(p, 2, y, track->artist, 22, color);
    draw_track_details(p, track, index, y, color);
    if (preview)
        draw_energy(p, &model->inputs[i], y, color);
    else
        sp_draw_track_state(p, i, x_at(runtime, columns[5]) + 5, y, runtime->area.w * 8 / 100 - 30);
}

static void draw_setting(const Paint *p, int index, int y, uint32_t color)
{
    const SpRuntime *runtime = p->runtime;
    char local[96];
    SettingRow row = row_content(runtime, index, local, sizeof local);
    int x = runtime->area.x + SP_INSET;
    int middle = x_at(runtime, 50), right = runtime->area.x + runtime->area.w - SP_INSET;
    sp_label(p, x, y, row.label, 21, middle - x - 12, color);
    sp_label(p, middle, y, row.value, 21, right - middle - 34, color);
    sp_label(p, right - 22, y, ">", 22, 22, color);
    sp_rect(p, middle - 12, y - 5, 1, 31, p->rule);
}

static void draw_folder(const Paint *p, int index, int y, uint32_t color)
{
    const SpRuntime *r = p->runtime;
    const SpModel *model = &r->model;
    const SpFolder *folder = index ? &model->folders.items[index - 1] : NULL;
    const char *label = folder ? folder->path : "Original playlist (reorder in place)";
    int x = r->area.x + SP_INSET, right = r->area.x + r->area.w - SP_INSET;
    sp_label(p, x, y, label, 21, right - x - 130, color);
    if (model->destination.id == (folder ? folder->id : 0))
        sp_label(p, right - 117, y, "Selected", 17, 100, p->energy);
}

static void draw_scrollbar(const Paint *p, int count)
{
    const SpRuntime *r = p->runtime;
    if (count <= r->visible)
        return;
    int height = r->visible * r->row_height;
    int thumb = (int)sp_clamp((double)height * r->visible / count, 12, height);
    int y = track_start(r) + (height - thumb) * r->top / (count - r->visible);
    int width = r->page == SP_TRACKS ? 8 : 4;
    sp_rect(p, r->area.x + r->area.w - width, y, width, thumb, p->rule);
}

static void draw_rows(const Paint *p)
{
    const SpRuntime *r = p->runtime;
    int count = item_count(r), start = row_start(r), y = track_start(r);
    bool table = table_page(r->page);
    for (int i = start; i < count && i - start < r->visible; ++i, y += r->row_height) {
        bool selected = i == r->cursor;
        uint32_t bg = selected ? p->select : (i % 2 ? p->stripe : p->bg);
        uint32_t fg = selected ? p->selected_text : p->text;
        sp_rect(p, r->area.x, y, r->area.w, r->row_height - 1, bg);
        int text_y = y + (r->row_height - (table ? 33 : 31)) / 2;
        if (table)
            draw_track(p, i, text_y, fg);
        else if (r->page == SP_DESTINATION)
            draw_folder(p, i, text_y, fg);
        else
            draw_setting(p, i, text_y, fg);
    }
    draw_scrollbar(p, count);
}

static void setup_control(const Paint *p, az_rect box, int index)
{
    const SpRuntime *r = p->runtime;
    char value[96];
    SettingRow row = row_content(r, index, value, sizeof value);
    bool preview = setup_action(r, index) == SETUP_PREVIEW;
    uint32_t bg = preview ? p->action : (r->cursor == index ? p->select : p->head);
    uint32_t fg = preview ? 0xffffff : p->text;
    sp_rect(p, box.x, box.y, box.w, box.h, bg);
    if (r->cursor == index)
        sp_rect(p, box.x, box.y, 3, box.h, p->energy);
    sp_label(p, box.x + 12, box.y + 8, row.label, 18, box.w - 46, fg);
    if (*row.value)
        sp_label(p, box.x + 155, box.y + 9, row.value, 17, box.w - 192, p->dim);
    sp_label(p, box.x + box.w - 27, box.y + 8, ">", 18, 20, fg);
}

static void draw_endpoints(const Paint *p, az_rect box, int y)
{
    const SpRuntime *r = p->runtime;
    sp_label(p, box.x + 20, y, "Opener", 16, 77, p->dim);
    sp_label(p, box.x + 101, y, endpoint(&r->model, r->options.opener), 17, box.w - 121, p->text);
    sp_label(p, box.x + 20, y + 25, "Closer", 16, 77, p->dim);
    sp_label(p, box.x + 101, y + 25, endpoint(&r->model, r->options.closer), 17, box.w - 121, p->text);
}

static void draw_setup(const Paint *p)
{
    const SpRuntime *r = p->runtime;
    az_rect arc = sp_setup_layout(r->area).card;
    int x = r->area.x + SP_INSET, w = arc.x - x - 14;
    int count = item_count(r);
    az_rect box = {x, arc.y, w, 165 + count * r->row_height};
    sp_card(p, box);
    sp_label(p, x + 19, box.y + 14, "Playlist", 23, w - 38, p->text);
    char summary[115], energy[96];
    snprintf(summary, sizeof summary, "%u tracks  /  USB %d", r->model.source.identity.total,
             r->model.stick + 1);
    sp_label(p, x + 19, box.y + 48, summary, 17, w - 38, p->dim);
    for (int i = 0; i < count; ++i)
        setup_control(p, (az_rect){x + 16, track_start(r) + i * r->row_height,
                      w - 32, r->row_height - 6}, i);
    draw_endpoints(p, box, track_start(r) + count * r->row_height + 5);
    energy_summary(r->energy_choice, energy, sizeof energy);
    snprintf(summary, sizeof summary, "Energy source: %s", energy);
    sp_draw_setup_arc(p, summary);
}

static void draw_footer(const Paint *p)
{
    const SpRuntime *r = p->runtime;
    const SpModel *model = &r->model;
    int x = r->area.x + SP_INSET, y = r->area.y + r->area.h - SP_FOOTER;
    int width = r->area.w - 2 * SP_INSET;
    sp_rect(p, r->area.x, y, r->area.w, SP_FOOTER, p->head);
    const char *status = status_text(r);
    if (*status) {
        sp_label(p, x, y + 8, status, 19, width, p->text);
        return;
    }
    if (r->page == SP_ORDER) {
        char metrics[200];
        snprintf(metrics, sizeof metrics, "Max tempo gap %.1f BPM  |  Key clashes %d  |  Missing energy %d  |  %d cached  |  Track energy 0-100",
                 model->planned.max_bpm, model->planned.key_warnings, model->unknown_energy, model->cache_hits);
        sp_label(p, x, y + 2, metrics, 17, width, p->text);
        if (model->destination.id) {
            const char *folder = model->destination.path;
            if (model->copy.outcome == AZ_PLAYLIST_CREATED)
                snprintf(metrics, sizeof metrics, "Saved %.180s", model->copy.name);
            else
                snprintf(metrics, sizeof metrics, "Save in %.180s", folder);
            sp_label(p, x, y + 23, metrics, 15, width, p->dim);
        } else if (model->fallback_energy)
            sp_label(p, x, y + 23, "* Full-track or waveform-height estimate", 15, width, p->dim);
    }
    if (r->page == SP_DESTINATION)
        sp_label(p, x, y + 8, "Choose a folder on this USB for a new playlist.", 19, width, p->dim);
}

static void draw_busy(const Paint *p)
{
    const SpRuntime *r = p->runtime;
    int total = atomic_load(&r->total), progress = atomic_load(&r->progress);
    char line[128];
    snprintf(line, sizeof line, "%s", job_title(r->job));
    if (total)
        snprintf(line, sizeof line, "%s   %d / %d", job_title(r->job), progress, total);
    int x = r->area.x + SP_INSET, y = track_start(r) + SP_INSET, width = r->area.w - 2 * SP_INSET;
    sp_label(p, x, y, line, 23, width, p->text);
    if (total) {
        sp_rect(p, x, y + 43, width, 7, p->head);
        sp_rect(p, x, y + 43, (int)(width * sp_clamp((double)progress / total, 0, 1)), 7, p->action);
    }
    const char *cancel = atomic_load(&r->cancel) ? "Cancelling..." : "BACK to cancel";
    sp_label(p, x, y + 67, cancel, 18, width, p->dim);
}

static void reveal_cursor(SpRuntime *r)
{
    if (r->cursor <= r->top)
        r->top = r->cursor;
    if (r->cursor >= row_start(r) + r->visible)
        r->top = r->cursor - r->visible + 1;
    if (r->page == SP_TRACKS)
        r->top = (int)sp_clamp(r->top, 0, fmax(0, item_count(r) - r->visible));
}

static void layout_rows(SpRuntime *r, az_rect area)
{
    if (r->page == SP_ORDER && sp_dashboard(r)) {
        az_rect list = sp_review_layout(r).list;
        r->visible = (list.h - SP_LIST_HEADER - 2) / SP_ROW;
        return;
    }
    int footer = r->page == SP_TRACKS ? SP_TRACK_FOOTER : SP_FOOTER;
    r->visible = (int)sp_clamp((area.y + area.h - footer - track_start(r)) / r->row_height, 1, 32);
}

static void draw_body(const Paint *p)
{
    SpRuntime *r = p->runtime;
    reveal_cursor(r);
    if (sp_dashboard(r)) {
        if (r->page == SP_ORDER) {
            sp_draw_review(p, sp_review_layout(r));
            return;
        }
        if (r->page == SP_SETUP) {
            draw_setup(p);
            return;
        }
    }
    if (table_page(r->page))
        draw_columns(p);
    draw_rows(p);
}

static void on_draw(az_draw *draw, az_rect area, void *user)
{
    SpRuntime *r = user;
    r->area = area;
    r->row_height = (int)sp_clamp(r->core->row_height(draw), 42, 54);
    layout_rows(r, area);
    Paint paint = palette(r, draw);
    sp_rect(&paint, area.x, area.y, area.w, area.h, paint.bg);
    bool working = busy(r);
    draw_header(&paint, working);
    if (working) {
        draw_busy(&paint);
        return;
    }
    draw_body(&paint);
    if (r->page == SP_TRACKS)
        sp_draw_track_footer(&paint);
    else
        draw_footer(&paint);
}

static void back_from_tracks(SpRuntime *r)
{
    if (r->model.setup.drafting) {
        sp_cancel_sequence(&r->model.setup);
        r->track_hint = NULL;
    } else {
        sp_open_page(r, SP_SETUP);
    }
}

static int back(SpRuntime *runtime)
{
    switch (runtime->page) {
    case SP_SETTINGS: return 0;
    case SP_ENERGY: sp_open_page(runtime, SP_SETTINGS); break;
    case SP_SETUP:
    case SP_NOTICE: sp_close_planner(runtime); break;
    case SP_TRACKS: back_from_tracks(runtime); break;
    case SP_ORDER:
        if (save_has_progress(&runtime->model))
            sp_close_planner(runtime);
        else
            sp_open_page(runtime, SP_SETUP);
        break;
    default: sp_open_page(runtime, SP_SETUP); break;
    }
    runtime->result = AZ_OK;
    runtime->sync_failed = false;
    return 1;
}

static void cycle_tempo(SpOptions *options)
{
    for (size_t i = 0; i < sizeof tempo_limits / sizeof *tempo_limits; ++i) {
        if (options->max_bpm == tempo_limits[i]) {
            options->max_bpm = tempo_limits[(i + 1) % (sizeof tempo_limits / sizeof *tempo_limits)];
            return;
        }
    }
}

static void settings_select(SpRuntime *runtime)
{
    SpOptions *options = &runtime->options;
    switch (runtime->cursor) {
    case 0: sp_open_page(runtime, SP_ENERGY); break;
    case 1:
        options->curve = (options->curve + 1) % SP_CURVES;
        runtime->core->cfg_set(SP_ID, "curve", options->curve);
        break;
    case 2:
        cycle_tempo(options);
        runtime->core->cfg_set(SP_ID, "tempo-limit", (int)options->max_bpm);
        break;
    case 3:
        options->halftime = !options->halftime;
        runtime->core->cfg_set(SP_ID, "half-tempo", options->halftime);
        break;
    case 4:
        options->time_aware = !options->time_aware;
        runtime->core->cfg_set(SP_ID, "time-aware", options->time_aware);
        break;
    }
}

static void setup_select(SpRuntime *runtime)
{
    int action = setup_action(runtime, runtime->cursor);
    switch (action) {
    case SETUP_TRACKS: sp_open_page(runtime, SP_TRACKS); break;
    case SETUP_DESTINATION: sp_post_job(runtime, SP_FOLDERS); break;
    case SETUP_PREVIEW:
    case SETUP_REFRESH:
        sp_reset_drag(runtime);
        sp_post_job(runtime, action == SETUP_PREVIEW ? SP_PREVIEW : SP_REFRESH);
        break;
    }
}

static void choose_destination(SpRuntime *runtime)
{
    SpModel *model = &runtime->model;
    model->destination = runtime->cursor ? model->folders.items[runtime->cursor - 1] : (SpFolder){0};
    sp_open_page(runtime, SP_SETUP);
}

static void choose_energy(SpRuntime *runtime)
{
    SpEnergyChoice *choice = &runtime->energy_choice;
    switch (runtime->cursor) {
    case 0:
        choice->mode = (choice->mode % (SP_ENERGY_COUNT - 1)) + 1;
        runtime->core->cfg_set(SP_ID, "energy-mode", choice->mode);
        break;
    case 1:
        choice->kind = (choice->kind % AZ_PHRASE_BRIDGE) + 1;
        runtime->core->cfg_set(SP_ID, "phrase-type", choice->kind);
        break;
    case 2:
        choice->occurrence = (choice->occurrence + 1) % SP_OCCURRENCE_COUNT;
        runtime->core->cfg_set(SP_ID, "occurrence", choice->occurrence);
        break;
    }
}

static void confirm_save(int yes, void *user)
{
    SpRuntime *runtime = user;
    runtime->confirmation_pending = false;
    if (yes && runtime->planner_open)
        sp_post_job(runtime, SP_APPLY);
    sp_redraw(runtime);
}

static int confirm_destination(SpRuntime *r)
{
    char message[192], playlist[96], folder[120];
    native_label(r->model.playlist_name, playlist, sizeof playlist);
    native_label(r->model.destination.path, folder, sizeof folder);
    snprintf(message, sizeof message, "Create \"%.60s (Set)\" in \"%.85s\" on USB %d?",
             playlist, folder, r->model.stick + 1);
    return r->core->confirm(SP_ID, "Create set playlist?", message, "Create playlist", confirm_save, r);
}

static int confirm_in_place(SpRuntime *r)
{
    char message[160], playlist[96];
    native_label(r->model.playlist_name, playlist, sizeof playlist);
    snprintf(message, sizeof message, "Save the reviewed order to \"%.95s\" on USB %d?", playlist, r->model.stick + 1);
    return r->core->confirm(SP_ID, "Save playlist order?", message, "Save order", confirm_save, r);
}

static void open_confirmation(SpRuntime *runtime)
{
    if (runtime->cursor || !runtime->model.can_resume || runtime->confirmation_pending)
        return;
    if (runtime->model.copy_receipt) {
        sp_post_job(runtime, SP_APPLY);
        return;
    }
    int status = runtime->model.destination.id ? confirm_destination(runtime) : confirm_in_place(runtime);
    runtime->confirmation_pending = status == 0;
    if (runtime->confirmation_pending)
        sp_reset_drag(runtime);
}

static void order_select(SpRuntime *runtime)
{
    if (runtime->cursor && sp_dashboard(runtime))
        runtime->compare = !runtime->compare;
    else
        open_confirmation(runtime);
}

static void select_row(SpRuntime *runtime)
{
    if (!item_count(runtime))
        return;
    switch (runtime->page) {
    case SP_SETTINGS: settings_select(runtime); break;
    case SP_NOTICE: break;
    case SP_SETUP: setup_select(runtime); break;
    case SP_TRACKS: sp_select_setup_track(runtime, false); break;
    case SP_ORDER: order_select(runtime); break;
    case SP_ENERGY: choose_energy(runtime); break;
    case SP_DESTINATION: choose_destination(runtime); break;
    }
}

static void move_cursor(SpRuntime *runtime, int index)
{
    runtime->cursor = (int)sp_clamp(index, 0, item_count(runtime) > 0 ? item_count(runtime) - 1 : 0);
}

static void tap_header(SpRuntime *r, int x, int y)
{
    if (r->planner_open && x < r->area.x + 70) {
        back(r);
        return;
    }
    if (r->page != SP_ORDER)
        return;
    if (can_edit_curve(r) && sp_contains(edit_button(r), x, y)) {
        back(r);
        return;
    }
    az_rect save = {save_x(r), r->area.y + 8, r->area.x + r->area.w - SP_INSET - save_x(r), 38};
    if (sp_contains(save, x, y)) {
        move_cursor(r, 0);
        open_confirmation(r);
    }
}

static bool tap_setup_arc(SpRuntime *r, const az_event *event)
{
    SpSetupLayout layout = sp_setup_layout(r->area);
    int x = event->x, y = event->y;
    if (!sp_contains(layout.card, x, y))
        return false;
    if (sp_contains(layout.preset, x, y)) {
        sp_reset_drag(r);
        r->options.curve = (r->options.curve + 1) % SP_CURVES;
        r->options.custom_arc = (SpArc){0};
    } else if (r->options.custom_arc.count && sp_contains(layout.reset, x, y)) {
        sp_reset_drag(r);
        r->options.custom_arc = (SpArc){0};
    }
    return true;
}

static void tap_row(SpRuntime *r, int y)
{
    if (y < 0 || y >= r->visible * r->row_height)
        return;
    int index = row_start(r) + y / r->row_height;
    if (index < item_count(r)) {
        move_cursor(r, index);
        if (r->page == SP_TRACKS)
            sp_select_setup_track(r, true);
        else
            select_row(r);
    }
}

static void tap_tracks(SpRuntime *r, const az_event *event)
{
    int start = track_start(r);
    if (event->y >= r->area.y + r->area.h - SP_TRACK_FOOTER)
        sp_tap_track_footer(r, event);
    else if (!sp_tap_track_scroll(r, event->x, event->y, start))
        tap_row(r, event->y - start);
}

static void tap_content(SpRuntime *r, const az_event *event)
{
    if (r->page == SP_TRACKS) {
        tap_tracks(r, event);
        return;
    }
    if (r->page == SP_ORDER && sp_dashboard(r)) {
        sp_tap_review(r, event);
        return;
    }
    if (r->page == SP_SETUP && sp_dashboard(r) && tap_setup_arc(r, event))
        return;
    tap_row(r, event->y - track_start(r));
}

static void tap(SpRuntime *r, const az_event *event)
{
    if (event->y < r->area.y + SP_HEADER) {
        tap_header(r, event->x, event->y);
        return;
    }
    tap_content(r, event);
}

static int idle_input(SpRuntime *runtime, const az_event *event)
{
    if (sp_dashboard(runtime)) {
        sp_poll_drag(runtime);
        if (sp_surface_drag(runtime, event))
            return 1;
    }
    switch (event->kind) {
    case AZ_EV_BACK: return back(runtime);
    case AZ_EV_KNOB:
        move_cursor(runtime, runtime->cursor + event->dir);
        sp_chart_follow(runtime);
        runtime->compare = false;
        return 1;
    case AZ_EV_CLICK: select_row(runtime); return 1;
    case AZ_EV_TAP: tap(runtime, event); return 1;
    default: return 0;
    }
}

static int on_input(const az_event *event, void *user)
{
    SpRuntime *runtime = user;
    if (busy(runtime)) {
        if (event->kind == AZ_EV_BACK)
            atomic_store(&runtime->cancel, true);
    } else if (!idle_input(runtime, event))
        return 0;
    sp_redraw(runtime);
    return 1;
}

static void completed(SpRuntime *runtime)
{
    if (runtime->result != AZ_OK)
        return;
    if (runtime->job != SP_APPLY)
        runtime->sync_failed = false;
    switch (runtime->job) {
    case SP_LOAD: sp_open_page(runtime, SP_SETUP); break;
    case SP_FOLDERS: sp_open_page(runtime, SP_DESTINATION); break;
    case SP_PREVIEW:
    case SP_REFRESH:
        sp_open_page(runtime, SP_ORDER);
        runtime->cursor = runtime->model.source.identity.total > 1 ? 2 : 1;
        break;
    default: break;
    }
}

void sp_ui_tick(SpRuntime *runtime)
{
    enum SpPhase phase = atomic_load(&runtime->phase);
    if (phase == SP_DONE) {
        completed(runtime);
        atomic_store(&runtime->phase, SP_IDLE);
        sp_redraw(runtime);
    } else if (phase == SP_WORKING) {
        int progress = atomic_load(&runtime->progress);
        if (progress != runtime->progress_seen) {
            runtime->progress_seen = progress;
            sp_redraw(runtime);
        }
    } else if (sp_poll_drag(runtime))
        sp_redraw(runtime);
}

const az_screen_v1 sp_screen = {.size = sizeof sp_screen, .on_draw = on_draw,
    .on_input = on_input, .flags = AZ_SCREEN_DEDICATED};


const az_surface_v1 sp_surface = {.size = sizeof sp_surface, .layer = AZ_LAYER_OVER_EP147,
    .views = AZ_VIEW_BIT(AZ_VIEW_BROWSE), .on_paint = on_draw, .on_input = on_input};
