/* SPDX-License-Identifier: GPL-3.0-only */
#define BEATPORT_MCP
#define main page_regressions
#include "test_beatport_remember.c"
#undef main

static size_t provider_count;
static const az_mcp_tool_v1 *published_tools;
static void (*answer)(int, void *);
static void *answer_user;

int az_mcp_register_tools(const az_core_v1 *owner, const char *id,
                          const az_mcp_tool_v1 *tools, size_t count, az_mcp_provider **out)
{
    assert(owner && !strcmp(id, MOD_ID));
    published_tools = tools;
    provider_count = count;
    *out = NULL;
    return AZ_OK;
}

void az_mcp_provider_tick(az_mcp_provider *provider)
{
    (void)provider;
}

static int confirm_forget(const char *id, const char *title, const char *message, const char *yes,
                         void (*callback)(int, void *), void *user)
{
    assert(!strcmp(id, MOD_ID) && title[0] && message[0] && yes[0]);
    if (answer) return -1;
    answer = callback;
    answer_user = user;
    return 0;
}

static void answer_forget(int yes)
{
    void (*callback)(int, void *) = answer;
    assert(callback);
    answer = NULL;
    callback(yes, answer_user);
    answer_user = NULL;
}

static const az_mcp_tool_v1 *find_tool(const char *name, enum az_mcp_grant grant)
{
    const az_mcp_tool_v1 *found = NULL;
    for (size_t i = 0; i < provider_count; ++i) {
        const az_mcp_tool_v1 *tool = &published_tools[i];
        if (!strcmp(tool->name, name)) {
            assert(!found && tool->invoke && tool->grant == grant);
            found = tool;
        }
    }
    assert(found);
    return found;
}

static int call_tool(const az_mcp_tool_v1 *tool, const char *json, uint64_t call, cmcp_json_t **result)
{
    cmcp_json_t *args = cmcp_json_parse_cstr(json);
    assert(args);
    int status = tool->invoke(args, call, 100, result, tool->user);
    assert(status != AZ_PENDING);
    cmcp_json_free(args);
    return status;
}

static void ask_forget(const az_mcp_tool_v1 *tool, const char *json, uint64_t call)
{
    cmcp_json_t *reply = NULL;
    assert(call_tool(tool, json, call, &reply) == AZ_OK && answer);
    assert(cmcp_json_bool(cmcp_json_object_get(reply, "confirmationRequested")));
    cmcp_json_free(reply);
}

int main(void)
{
    assert(page_regressions() == 0 && provider_count == 3);
    static const az_core_v1 tools_core = { .size = sizeof tools_core, .cfg_set = set_cfg,
        .request_redraw = request_redraw, .confirm = confirm_forget };
    C = &tools_core;
    const az_mcp_tool_v1 *published_status = find_tool("status", AZ_MCP_READ);
    const az_mcp_tool_v1 *published_options = find_tool("set_options", AZ_MCP_SAVED);
    const az_mcp_tool_v1 *published_forget = find_tool("forget", AZ_MCP_SAVED);
    cmcp_json_t *result = NULL;
    strcpy(published.username, "fixture-login");
    assert(call_tool(published_status, "{}", 1, &result) == AZ_OK && result);
    assert(!cmcp_json_object_get(result, "username"));
    cmcp_json_free(result);
    result = NULL;
    assert(call_tool(published_options, "{\"key\":\"settings\",\"delaySeconds\":50,\"attempts\":2}", 2,
                     &result) == AZ_OK && result);
    assert(configured.delay_sec == 50 && cfg_delay == 50 && configured.max_attempts == 2 && cfg_attempts == 2);
    assert(cmcp_json_int(cmcp_json_object_get(result, "delaySeconds")) == 50);
    assert(cmcp_json_int(cmcp_json_object_get(result, "attempts")) == 2);
    cmcp_json_free(result);
    int previous = forget_calls;
    ask_forget(published_forget, "{\"key\":\"cancelled\"}", 3);
    result = NULL;
    assert(call_tool(published_forget, "{\"key\":\"busy\"}", 4, &result) == AZ_BUSY && !result);
    assert(forget_calls == previous);
    answer_forget(0);
    assert(forget_calls == previous);
    ask_forget(published_forget, "{\"key\":\"approved\"}", 5);
    assert(forget_calls == previous);
    answer_forget(1);
    assert(forget_calls == previous + 1);
    puts("Beatport Remember MCP tool tests passed");
    return 0;
}
