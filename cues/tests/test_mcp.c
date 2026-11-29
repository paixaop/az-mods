/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "../mcp.c"

static cues_config active;
static cues_revisions revisions;
static int commit_blocked;
static cmcp_json_t *reply;
static int reply_status;
static unsigned provider_stops, worker_attempts;
static int register_status, worker_status;
static max_align_t fake_provider;
static const az_mcp_tool_v1 *published_tools;
static size_t published_count;
static cmcp_json_t *pending_args;
static unsigned previews, applications;

static az_mcp_provider *registered_provider(void)
{
    return (az_mcp_provider *)&fake_provider;
}

const cues_config *cues_settings_config(void)
{
    return &active;
}

void cues_settings_revisions(cues_revisions *out)
{
    *out = revisions;
}

int cues_settings_remote_apply(const cues_config *config, unsigned expected)
{
    if (commit_blocked)
        return AZ_BUSY;
    if (expected != revisions.active)
        return AZ_STALE;
    active = *config;
    ++revisions.active;
    return AZ_OK;
}

int cues_settings_remote_save(unsigned expected)
{
    if (expected != revisions.active)
        return AZ_STALE;
    revisions.saved = expected;
    return AZ_OK;
}

static bool current_track_request(int deck, uint64_t load, unsigned revision)
{
    return deck == 0 && load == 5 && revision == revisions.active;
}

int cues_mcp_apply_track(int deck, uint64_t load, unsigned revision)
{
    if (!current_track_request(deck, load, revision))
        return AZ_STALE;
    ++applications;
    return AZ_OK;
}

int cues_mcp_request_preview(int deck, uint64_t load, unsigned revision, uint64_t call)
{
    if (!current_track_request(deck, load, revision) || call != 9)
        return AZ_STALE;
    ++previews;
    return AZ_PENDING;
}

int az_mcp_register_tools(const az_core_v1 *core, const char *id,
                          const az_mcp_tool_v1 *entries, size_t count, az_mcp_provider **out)
{
    (void)core;
    assert(!strcmp(id, CUES_ID) && count == 19);
    if (register_status == AZ_OK) {
        published_tools = entries;
        published_count = count;
    }
    *out = register_status == AZ_OK ? registered_provider() : NULL;
    return register_status;
}

void az_mcp_provider_stop(az_mcp_provider *p)
{
    assert(p == registered_provider());
    ++provider_stops;
}

int az_mcp_provider_complete(az_mcp_provider *p, uint64_t id, int status, cmcp_json_t *result)
{
    assert(p == registered_provider() && id == 9);
    cmcp_json_free(reply);
    reply = result;
    reply_status = status;
    return AZ_OK;
}

void az_mcp_provider_tick(az_mcp_provider *p)
{
    (void)p;
}

static const az_mcp_tool_v1 *find_tool(const char *name)
{
    const az_mcp_tool_v1 *found = NULL;
    for (size_t i = 0; i < published_count; ++i) {
        const az_mcp_tool_v1 *entry = &published_tools[i];
        if (!strcmp(entry->name, name)) {
            assert(!found && entry->invoke);
            found = entry;
        }
    }
    assert(found);
    return found;
}

static int run(const char *name, const char *json)
{
    const az_mcp_tool_v1 *tool = find_tool(name);
    cmcp_json_t *arguments = cmcp_json_parse_cstr(json);
    assert(arguments && !pending_args);
    cmcp_json_free(reply);
    reply = NULL;
    cmcp_json_t *immediate = NULL;
    int status = tool->invoke(arguments, 9, az_mcp_clock() + AZ_MCP_NS, &immediate, tool->user);
    if (status == AZ_PENDING) {
        assert(!immediate);
        if (atomic_load(&job.phase) != WORK) {
            pending_args = arguments;
            return status;
        }
        worker_step(&job);
        cues_mcp_tick();
        worker_step(&job);
        assert(reply);
        status = reply_status;
    } else {
        reply = immediate;
    }
    cmcp_json_free(arguments);
    return status;
}

static void prepare(void)
{
    cues_config_default(&active);
    active.group_count = 0;
    revisions = (cues_revisions){ .active = 1, .saved = 1, .available = 1 };
    generation = 100;
}

static void test_groups_rules(void)
{
    prepare();
    assert(run("rules_list", "{}") == AZ_OK);
    assert(cmcp_json_array_len(cmcp_json_object_get(reply, "rules")) == 0);
    assert(run("groups_create",
               "{\"key\":\"fixture\",\"configVersion\":\"64-1\",\"group\":{\"name\":\"first\"}}") == AZ_OK);
    assert(run("groups_list", "{}") == AZ_OK);
    assert(cmcp_json_array_len(cmcp_json_object_get(reply, "groups")) == 1);
    assert(run("groups_get", "{\"groupRef\":\"64-1:g1\"}") == AZ_STALE);
    assert(run("groups_get", "{\"groupRef\":\"64-2:g1\"}") == AZ_OK);
    assert(run("groups_update",
               "{\"key\":\"fixture\",\"configVersion\":\"64-2\",\"groupRef\":\"64-2:g1\",\"patch\":{\"name\":\"renamed\"}}") == AZ_OK);
    assert(!strcmp(active.groups[0].name, "renamed"));

    const char *add = "{\"key\":\"create-rule\",\"configVersion\":\"64-3\",\"newGroup\":{\"name\":\"second\"},"
        "\"rule\":{\"type\":\"hot\",\"pad\":\"A\",\"anchor\":{\"type\":\"absolute\",\"absolute\":{\"value\":10,\"unit\":\"seconds\"}}}}";
    assert(run("rules_create", add) == AZ_OK);
    assert(active.group_count == 2 && active.groups[1].rule_count == 1);
    assert(!strcmp(az_mcp_string(reply, "ruleRef"), "64-4:g2:r1"));
    assert(run("rules_list", "{\"groupRef\":\"64-4:g2\"}") == AZ_OK);
    assert(cmcp_json_array_len(cmcp_json_object_get(reply, "rules")) == 1);
    assert(run("rules_list", "{\"offset\":8}") == AZ_STALE);
    assert(run("rules_get", "{\"groupRef\":\"64-4:g2\",\"ruleRef\":\"64-4:g2:r1\"}") == AZ_OK);
    assert(run("rules_update",
               "{\"key\":\"fixture\",\"configVersion\":\"64-4\",\"groupRef\":\"64-4:g2\",\"ruleRef\":\"64-4:g2:r1\","
               "\"patch\":{\"name\":\"hot\"}}") == AZ_OK);
    assert(!strcmp(active.groups[1].rules[0].name, "hot"));
    assert(run("groups_delete",
               "{\"key\":\"fixture\",\"configVersion\":\"64-5\",\"groupRef\":\"64-5:g2\"}") == AZ_INVALID);
    assert(run("groups_move",
               "{\"key\":\"fixture\",\"configVersion\":\"64-5\",\"groupRef\":\"64-5:g2\",\"position\":1}") == AZ_OK);
    assert(!strcmp(active.groups[0].name, "second"));
    assert(run("rules_delete",
               "{\"key\":\"fixture\",\"configVersion\":\"64-6\",\"groupRef\":\"64-6:g1\",\"ruleRef\":\"64-6:g1:r1\"}") == AZ_OK);
    assert(run("groups_delete",
               "{\"key\":\"fixture\",\"configVersion\":\"64-7\",\"groupRef\":\"64-7:g1\"}") == AZ_OK);
    assert(active.group_count == 1 && !strcmp(active.groups[0].name, "renamed"));
}

static void test_settings(void)
{
    prepare();
    assert(run("config_status", "{}") == AZ_OK);
    assert(!strcmp(az_mcp_string(reply, "saveState"), "saved"));
    assert(run("settings_get", "{}") == AZ_OK);
    const char *patch = "{\"key\":\"change-settings\",\"configVersion\":\"64-1\",\"patch\":{\"enabled\":true}}";
    commit_blocked = 1;
    assert(run("settings_update", patch) == AZ_BUSY);
    commit_blocked = 0;
    assert(run("settings_update", patch) == AZ_OK);
    assert(active.enabled && revisions.active == 2);
    assert(!strcmp(az_mcp_string(reply, "saveState"), "savePending"));
    assert(run("settings_update", patch) == AZ_STALE);
    assert(run("config_save", "{\"key\":\"fixture\",\"configVersion\":\"64-2\"}") == AZ_OK);
    assert(!strcmp(az_mcp_string(reply, "saveState"), "saved"));
    assert(run("config_validate", "{\"document\":{\"version\":1,\"config\":{},\"groups\":[]}}") == AZ_OK);
    assert(revisions.active == 2);
    assert(run("config_apply",
               "{\"key\":\"fixture\",\"configVersion\":\"64-2\",\"document\":{\"version\":1,\"config\":{},\"groups\":[]}}") == AZ_OK);
    assert(revisions.active == 3);
    assert(run("config_validate", "{\"document\":{\"version\":99}}") == AZ_INVALID);
}

static void test_track_tools(void)
{
    prepare();
    assert(find_tool("preview")->grant == AZ_MCP_READ);
    assert(find_tool("apply_to_deck")->grant == AZ_MCP_SAVED);
    assert(run("preview", "{\"deck\":1,\"loadEpoch\":\"5\",\"configVersion\":\"64-1\"}") == AZ_PENDING);
    assert(previews == 1 && !applications && !reply && pending_args);
    cues_plan plan = { .count = 1, .points = { { .slot = 3, .comment = "Preview only" } } };
    cues_mcp_preview_complete(9, AZ_OK, &plan);
    cmcp_json_free(pending_args);
    pending_args = NULL;
    const cmcp_json_t *points = cmcp_json_object_get(reply, "points");
    assert(reply_status == AZ_OK && cmcp_json_array_len(points) == 1 && !applications);
    const cmcp_json_t *point = cmcp_json_array_at(points, 0);
    assert(cmcp_json_int(cmcp_json_object_get(point, "slot")) == 3);
    const char *comment = az_mcp_string(point, "comment");
    assert(comment && !strcmp(comment, "Preview only"));

    assert(run("apply_to_deck",
               "{\"key\":\"apply\",\"deck\":1,\"loadEpoch\":\"5\",\"configVersion\":\"64-1\"}") == AZ_OK);
    const char *placement = az_mcp_string(reply, "placement");
    assert(applications == 1 && previews == 1 && placement && !strcmp(placement, "requested"));
    assert(run("apply_to_deck",
               "{\"key\":\"stale\",\"deck\":1,\"loadEpoch\":\"4\",\"configVersion\":\"64-1\"}") == AZ_STALE);
    assert(applications == 1 && previews == 1 && !reply);
}

static int fake_thread(const char *id, const char *name, void *(*fn)(void *), void *user)
{
    assert(!strcmp(id, CUES_ID) && !strcmp(name, "cues-mcp-edit"));
    assert(fn && user);
    ++worker_attempts;
    return worker_status;
}

static void test_startup(void)
{
    static const az_core_v1 core = { .size = sizeof core, .thread_start = fake_thread };
    register_status = AZ_BUSY;
    assert(cues_mcp_init(&core) == AZ_BUSY);
    assert(!worker_attempts && !provider_stops && !provider);
    register_status = AZ_OK;
    worker_status = -1;
    assert(cues_mcp_init(&core) == AZ_FAILED);
    assert(worker_attempts == 1 && provider_stops == 1 && !provider);
    worker_status = 0;
    assert(cues_mcp_init(&core) == AZ_OK);
    assert(worker_attempts == 2 && provider_stops == 1 && provider == registered_provider());
}

int main(void)
{
    test_startup();
    test_groups_rules();
    test_settings();
    test_track_tools();
    cmcp_json_free(reply);
    puts("Cues MCP tool tests passed");
    return 0;
}
