/* SPDX-License-Identifier: GPL-3.0-only */
#define ANCHOR_MCP
#define main deck_regressions
#include "test_lifecycle.c"
#undef main

static const az_mcp_tool_v1 *registered_tools;
static size_t registered_count;

int az_mcp_register_tools(const az_core_v1 *owner, const char *id,
                          const az_mcp_tool_v1 *tools, size_t count, az_mcp_provider **out)
{
    assert(owner && !strcmp(id, MOD_ID));
    registered_tools = tools;
    registered_count = count;
    *out = NULL;
    return AZ_OK;
}

void az_mcp_provider_tick(az_mcp_provider *provider)
{
    (void)provider;
}

static cmcp_json_t *call(const char *name, const char *args, int expected)
{
    cmcp_json_t *json = cmcp_json_parse_cstr(args);
    cmcp_json_t *out = NULL;
    assert(json);
    for (size_t i = 0; i < registered_count; ++i) {
        const az_mcp_tool_v1 *tool = &registered_tools[i];
        if (!strcmp(tool->name, name)) {
            assert(tool->invoke(json, 1, 900, &out, tool->user) == expected);
            cmcp_json_free(json);
            return out;
        }
    }
    assert(0);
}

static void expect_guide_target(unsigned position, unsigned rate, const char *expected_label)
{
    cmcp_json_t *result = call("read_guide", "{}", AZ_OK);
    const char *label = cmcp_json_string(cmcp_json_object_get(result, "incomingTarget"));
    assert(label && !strcmp(label, expected_label));
    expect_ms(cmcp_json_int(cmcp_json_object_get(result, "incomingTargetMs")), position, rate);
    cmcp_json_free(result);
}

int main(void)
{
    assert(deck_regressions() == 0 && registered_count == 5);
    fixture_t a = {0}, b = {0};
    loaded(&a, 0, 16, AZ_PLAYBACK_PLAYING, 1);
    loaded(&b, 1, 17, AZ_PLAYBACK_PAUSED, 16);
    b.hot[0].start_s = 24;
    b.hot[0].valid |= AZ_CUE_COMMENT;
    snprintf(b.hot[0].comment, sizeof b.hot[0].comment, "Break");
    FIELD(&b, cues, live_hot, CUES_LIVE_HOT, AZ_AVAIL_READY, 1);
    publish(&a, AZ_STATUS_INITIAL, watch.topics);
    publish(&b, AZ_STATUS_INITIAL, watch.topics);
    settings_set(SET_RULE, AN_RULE_GRID16);

    cmcp_json_t *result = call("read_guide", "{}", AZ_OK);
    assert(cmcp_json_int(cmcp_json_object_get(result, "incomingDeck")) == 2);
    char prior_label[64];
    const char *label = cmcp_json_string(cmcp_json_object_get(result, "incomingTarget"));
    assert(label && *label && strcmp(label, "HC3 Break"));
    snprintf(prior_label, sizeof prior_label, "%s", label);
    expect_ms(cmcp_json_int(cmcp_json_object_get(result, "incomingTargetMs")), 32000, b.rate);
    cmcp_json_free(result);
    result = call("list_targets", "{\"role\":\"incoming\",\"kind\":\"hotCues\"}", AZ_OK);
    assert(cmcp_json_int(cmcp_json_object_get(result, "deck")) == 2);
    assert(!strcmp(cmcp_json_string(cmcp_json_object_get(result, "loadEpoch")), "17"));
    const cmcp_json_t *targets = cmcp_json_object_get(result, "targets");
    assert(cmcp_json_array_len(targets) == 1);
    const cmcp_json_t *target = cmcp_json_array_at(targets, 0);
    expect_ms(cmcp_json_int(cmcp_json_object_get(target, "positionMs")), 24000, b.rate);
    assert(!strcmp(cmcp_json_string(cmcp_json_object_get(target, "label")), "HC3 Break"));
    cmcp_json_free(result);
    cmcp_json_free(call("set_target", "{\"role\":\"incoming\",\"kind\":\"hotCues\","
                                     "\"loadEpoch\":\"16\",\"positionMs\":24000}", AZ_STALE));
    expect_guide_target(32000, b.rate, prior_label);
    cmcp_json_free(call("set_target", "{\"role\":\"incoming\",\"kind\":\"hotCues\","
                                     "\"loadEpoch\":\"17\",\"positionMs\":24000}", AZ_OK));
    expect_guide_target(24000, b.rate, "HC3 Break");
    settings_set(SET_RULE, AN_RULE_PHRASE);
    settings_set(SET_PHRASE, AN_CAT_CHORUS);
    result = call("set_settings", "{\"setting\":\"a-retry\",\"expected\":0,\"value\":1}", AZ_OK);
    assert(cmcp_json_int(cmcp_json_object_get(result, "a-retry")) == 1);
    cmcp_json_free(result);
    cmcp_json_free(call("set_target", "{\"role\":\"outgoing\",\"loadEpoch\":\"16\","
                                     "\"positionMs\":32000}", AZ_OK));
    move_head(&a, 25);
    result = call("read_guide", "{}", AZ_OK);
    expect_ms(cmcp_json_int(cmcp_json_object_get(result, "outgoingTargetMs")), 96000, a.rate);
    assert(!strcmp(cmcp_json_string(cmcp_json_object_get(result, "outgoingTarget")), "BUILD END"));
    cmcp_json_free(result);
    expect_guide_target(24000, b.rate, "HC3 Break");
    int original = settings_get(SET_SHOW);
    result = call("get_settings", "{}", AZ_OK);
    assert(cmcp_json_int(cmcp_json_object_get(result, "show")) == original);
    cmcp_json_free(result);
    char change[128];
    snprintf(change, sizeof change, "{\"setting\":\"show\",\"expected\":%d,\"value\":%d}", original, !original);
    cmcp_json_free(call("set_settings", change, AZ_OK));
    assert(settings_get(SET_SHOW) == !original);
    puts("Anchor MCP tool tests passed");
    return 0;
}
