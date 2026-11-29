/* SPDX-License-Identifier: GPL-3.0-only */
#include "mod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool sp_has_destination(const SpRuntime *r)
{
    return AZ_LIB_HAS(r->library, playlist_copy_status) && r->library->playlist_copy;
}

void sp_clear_folders(SpFolders *folders)
{
    free(folders->items);
    *folders = (SpFolders){0};
}

static bool grow_folders(SpFolders *list)
{
    if (list->count < list->capacity)
        return true;
    int capacity = list->capacity ? list->capacity * 2 : 32;
    SpFolder *items = realloc(list->items, (size_t)capacity * sizeof *items);
    if (!items)
        return false;
    list->items = items;
    list->capacity = capacity;
    return true;
}

static bool valid_folder(int id, const char *name, int folder)
{
    return folder && id > 0 && name && *name && strlen(name) < AZ_PLAYLIST_COPY_NAME_MAX;
}

static int collect_folder(int id, int parent, const char *name, int folder, void *user)
{
    SpRuntime *r = user;
    SpFolders *list = &r->model.folders;
    if (sp_cancelled(r))
        return list->error = AZ_CANCELLED;
    if (!valid_folder(id, name, folder))
        return 0;
    if (list->count >= SP_MAX_ENTRIES)
        return list->error = AZ_LIMIT;
    if (!grow_folders(list))
        return list->error = AZ_FAILED;
    SpFolder *item = &list->items[list->count++];
    *item = (SpFolder){.id = (uint32_t)id, .parent = parent > 0 ? (uint32_t)parent : 0};
    snprintf(item->name, sizeof item->name, "%s", name);
    return 0;
}

static int folder_id_cmp(const void *a, const void *b)
{
    uint32_t left = ((const SpFolder *)a)->id, right = ((const SpFolder *)b)->id;
    return (left > right) - (left < right);
}

static int folder_path_cmp(const void *a, const void *b)
{
    const SpFolder *left = a, *right = b;
    int result = strcmp(left->path, right->path);
    return result ? result : folder_id_cmp(a, b);
}

static const SpFolder *folder_parent(const SpFolders *list, const SpFolder *folder)
{
    SpFolder key = {.id = folder->parent};
    return bsearch(&key, list->items, (size_t)list->count, sizeof *list->items, folder_id_cmp);
}

static void folder_path(const SpFolders *list, SpFolder *folder)
{
    char path[sizeof folder->path];
    snprintf(folder->path, sizeof folder->path, "%s", folder->name);
    const SpFolder *parent = folder_parent(list, folder);
    for (int depth = 0; parent && depth < 32; ++depth) {
        int n = snprintf(path, sizeof path, "%s / %s", parent->name, folder->path);
        if (n >= (int)sizeof path)
            break;
        memcpy(folder->path, path, (size_t)n + 1);
        parent = folder_parent(list, parent);
    }
}

static void sort_folders(SpFolders *list)
{
    if (!list->count)
        return;
    qsort(list->items, (size_t)list->count, sizeof *list->items, folder_id_cmp);
    for (int i = 0; i < list->count; ++i)
        folder_path(list, &list->items[i]);
    qsort(list->items, (size_t)list->count, sizeof *list->items, folder_path_cmp);
}

int sp_read_folders(SpRuntime *r)
{
    SpFolders *list = &r->model.folders;
    sp_clear_folders(list);
    int status = r->library->lib_playlists(SP_ID, r->model.stick, collect_folder, r);
    if (list->error)
        return list->error;
    if (status != AZ_OK)
        return status < 0 ? status : AZ_LIMIT;
    status = sp_order_check(r);
    if (status == AZ_OK)
        sort_folders(list);
    return status;
}

static int submit_copy(SpRuntime *r)
{
    SpModel *model = &r->model;
    const az_playlist_order_v1 *order = &model->source.identity;
    if (sp_cancelled(r))
        return AZ_CANCELLED;
    uint32_t *positions = malloc(order->total * sizeof *positions);
    if (!positions)
        return AZ_FAILED;
    for (uint32_t i = 0; i < order->total; ++i)
        positions[i] = (uint32_t)model->target[i] + 1;
    az_playlist_copy_v1 request = {.size = sizeof request, .version = AZ_DATA_VERSION,
        .stick = (uint32_t)model->stick, .playlist_id = (uint32_t)model->playlist,
        .folder_id = model->destination.id, .folder_parent = model->destination.parent,
        .count = order->total, .positions = positions, .source_generation = order->source_generation,
        .library_id = order->library_id, .revision = order->revision};
    memcpy(request.folder_name, model->destination.name, sizeof request.folder_name);
    int status = r->library->playlist_copy(SP_ID, &request, &model->copy_receipt);
    free(positions);
    return status;
}

static int poll_copy(SpRuntime *r, az_playlist_copy_result_v1 *result)
{
    for (int i = 0; i < 1500; ++i) {
        int status = r->library->playlist_copy_status(SP_ID, r->model.copy_receipt, result);
        if (status != AZ_PENDING && status != AZ_BUSY)
            return status;
        sp_delay();
    }
    return AZ_PENDING;
}

static int finish_copy(SpRuntime *r, az_playlist_copy_result_v1 *result, int status)
{
    SpModel *model = &r->model;
    if (status == AZ_PENDING)
        return status;
    model->copy_receipt = 0;
    if (status != AZ_OK) {
        model->copy.outcome = AZ_PLAYLIST_CREATE_UNCERTAIN;
        model->can_resume = false;
        return AZ_FAILED;
    }
    model->copy = *result;
    model->can_resume = result->outcome == AZ_PLAYLIST_NOT_CREATED && result->status != AZ_STALE;
    r->sync_failed = result->outcome == AZ_PLAYLIST_CREATED && result->device_library != AZ_PDB_CURRENT;
    return r->sync_failed ? AZ_FAILED : result->status;
}

int sp_save_destination(SpRuntime *r)
{
    if (!sp_has_destination(r))
        return AZ_UNSUPPORTED;
    if (!r->model.copy_receipt) {
        int status = submit_copy(r);
        if (status != AZ_PENDING) {
            r->model.can_resume = status != AZ_STALE;
            return status == AZ_OK ? AZ_FAILED : status;
        }
    }
    az_playlist_copy_result_v1 result = {.size = sizeof result, .version = AZ_DATA_VERSION};
    int status = poll_copy(r, &result);
    return finish_copy(r, &result, status);
}
