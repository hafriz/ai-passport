#include "badge_opencode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "badge_json.h"

static uint32_t json_u32(const badge_json_t *node, bool *ok)
{
    bool number_ok = false;
    double value = badge_json_number(node, &number_ok);

    if (ok != NULL) {
        *ok = number_ok;
    }
    if (!number_ok || value <= 0.0) {
        return 0U;
    }
    if (value > (double)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)value;
}

void badge_opencode_sanitize(const char *source, char *destination, size_t capacity)
{
    size_t out_len = 0U;
    size_t i = 0U;

    if (destination == NULL || capacity == 0U) {
        return;
    }
    destination[0] = '\0';
    if (source == NULL) {
        return;
    }
    while (source[i] != '\0') {
        unsigned char c = (unsigned char)source[i];
        char output = '?';

        if (c == '\n' || c == '\r' || c == '\t') {
            output = ' ';
            ++i;
        } else if (c >= 0x20U && c <= 0x7eU) {
            output = (char)c;
            ++i;
        } else if (c >= 0x80U) {
            /* Consume one UTF-8 sequence and emit a single replacement. */
            size_t extra = 0U;
            if (c >= 0xc0U && c <= 0xdfU) {
                extra = 1U;
            } else if (c >= 0xe0U && c <= 0xefU) {
                extra = 2U;
            } else if (c >= 0xf0U && c <= 0xf4U) {
                extra = 3U;
            }
            ++i;
            while (extra > 0U && source[i] != '\0') {
                unsigned char cont = (unsigned char)source[i];
                if (cont < 0x80U || cont > 0xbfU) {
                    break;
                }
                ++i;
                --extra;
            }
        } else {
            output = '?';
            ++i;
        }
        if (out_len + 1U < capacity) {
            destination[out_len++] = output;
        }
    }
    destination[out_len] = '\0';

    /* Match Python str.strip(): drop leading/trailing whitespace (spaces). */
    {
        size_t start = 0U;
        size_t end = out_len;
        size_t write = 0U;

        while (start < end && destination[start] == ' ') {
            ++start;
        }
        while (end > start && destination[end - 1U] == ' ') {
            --end;
        }
        if (start > 0U && end > start) {
            memmove(destination, destination + start, end - start);
        }
        write = end - start;
        destination[write] = '\0';
        if (write > capacity - 1U) {
            destination[capacity - 1U] = '\0';
        }
    }
}

static double timestamp_seconds(const badge_json_t *node)
{
    bool ok = false;
    double value;

    if (node == NULL) {
        return 0.0;
    }
    if (node->type == BADGE_JSON_NUMBER) {
        value = badge_json_number(node, &ok);
    } else if (node->type == BADGE_JSON_STRING) {
        const char *text = badge_json_string(node);
        value = 0.0;
        if (text != NULL) {
            char *end = NULL;
            value = strtod(text, &end);
            ok = end != NULL && *end == '\0';
        }
    } else {
        return 0.0;
    }
    if (!ok || value <= 0.0) {
        return 0.0;
    }
    if (value > 100000000000.0) {
        value /= 1000.0;
    }
    return value;
}

static double time_from_object(const badge_json_t *object)
{
    const badge_json_t *time;

    if (object == NULL) {
        return 0.0;
    }
    time = badge_json_object_get(object, "time");
    if (time != NULL && time->type == BADGE_JSON_OBJECT) {
        double value = timestamp_seconds(badge_json_object_get(time, "completed"));
        if (value > 0.0) {
            return value;
        }
        value = timestamp_seconds(badge_json_object_get(time, "updated"));
        if (value > 0.0) {
            return value;
        }
        return timestamp_seconds(badge_json_object_get(time, "created"));
    }
    if (object->type == BADGE_JSON_OBJECT) {
        double createdAt = timestamp_seconds(badge_json_object_get(object, "createdAt"));
        if (createdAt > 0.0) {
            return createdAt;
        }
        return timestamp_seconds(badge_json_object_get(object, "created"));
    }
    return 0.0;
}

static void copy_sanitized_value(const char *source, char *destination, size_t capacity)
{
    char temporary[512];

    if (capacity == 0U) {
        return;
    }
    if (source == NULL) {
        destination[0] = '\0';
        return;
    }
    badge_opencode_sanitize(source, temporary, sizeof(temporary));
    /* Sanitize already truncates only to the temporary bound; trim by copying
     * through the destination bound. */
    snprintf(destination, capacity, "%s", temporary);
    destination[capacity - 1U] = '\0';
}

static const char *json_string_field(const badge_json_t *object, const char *key)
{
    return badge_json_string(badge_json_object_get(object, key));
}

static void model_name_from(const badge_json_t *node, char *destination, size_t capacity)
{
    const char *text = NULL;

    if (destination == NULL || capacity == 0U) {
        return;
    }
    destination[0] = '\0';
    if (node == NULL) {
        return;
    }
    if (node->type == BADGE_JSON_STRING) {
        copy_sanitized_value(node->value.string, destination, capacity);
        return;
    }
    if (node->type != BADGE_JSON_OBJECT) {
        return;
    }
    text = json_string_field(node, "id");
    if (text == NULL || text[0] == '\0') {
        text = json_string_field(node, "modelID");
    }
    if (text == NULL || text[0] == '\0') {
        text = json_string_field(node, "modelId");
    }
    if (text == NULL || text[0] == '\0') {
        text = json_string_field(node, "name");
    }
    if (text != NULL) {
        copy_sanitized_value(text, destination, capacity);
    }
}

static uint32_t token_count_from(const badge_json_t *tokens)
{
    static const char *const keys[] = {"input", "output", "reasoning"};
    uint32_t total = 0U;
    size_t i;

    if (tokens == NULL || tokens->type != BADGE_JSON_OBJECT) {
        return 0U;
    }
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        bool ok = false;
        uint32_t value = json_u32(badge_json_object_get(tokens, keys[i]), &ok);
        if (ok && total <= UINT32_MAX - value) {
            total += value;
        }
    }
    return total;
}

bool badge_opencode_extract_detail(const char *messages, size_t length,
                                   badge_oc_detail_t *out)
{
    badge_json_t *root;
    const badge_json_t *items = NULL;
    const badge_json_t *item;
    const badge_json_t *latest_info = NULL;
    const badge_json_t *latest_parts = NULL;
    double latest_time = -1.0;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (messages == NULL || length == 0U) {
        return false;
    }
    root = badge_json_parse(messages, length);
    if (root == NULL) {
        return false;
    }
    if (root->type == BADGE_JSON_ARRAY) {
        items = badge_json_array_first(root);
    } else if (root->type == BADGE_JSON_OBJECT) {
        const badge_json_t *nested = badge_json_object_get(root, "data");
        if (nested == NULL) {
            nested = badge_json_object_get(root, "messages");
        }
        if (nested != NULL && nested->type == BADGE_JSON_ARRAY) {
            items = badge_json_array_first(nested);
        }
    }

    for (item = items; item != NULL; item = item->next) {
        const badge_json_t *info;
        const badge_json_t *parts = NULL;
        const char *role;
        const char *type;
        bool is_assistant;
        double created;

        if (item->type != BADGE_JSON_OBJECT) {
            continue;
        }
        info = badge_json_object_get(item, "info");
        if (info == NULL || info->type != BADGE_JSON_OBJECT) {
            info = item;
        }
        badge_json_t *parts_node = (badge_json_t *)badge_json_object_get(item, "parts");
        if (parts_node == NULL) {
            parts_node = (badge_json_t *)badge_json_object_get(info, "content");
        }
        if (parts_node != NULL && parts_node->type == BADGE_JSON_ARRAY) {
            parts = badge_json_array_first(parts_node);
        }
        role = json_string_field(info, "role");
        type = json_string_field(info, "type");
        is_assistant = (role != NULL && strcmp(role, "assistant") == 0) ||
                       (type != NULL && strcmp(type, "assistant") == 0) ||
                       (role == NULL && type == NULL &&
                        badge_json_object_get(info, "model") != NULL &&
                        badge_json_object_get(info, "model")->type == BADGE_JSON_OBJECT);
        if (!is_assistant) {
            continue;
        }
        created = time_from_object(info);
        if (latest_info == NULL || created >= latest_time) {
            latest_time = created;
            latest_info = info;
            latest_parts = parts;
        }
    }

    if (latest_info != NULL) {
        const char *agent = json_string_field(latest_info, "agent");
        const char *mode = json_string_field(latest_info, "mode");
        const badge_json_t *model = badge_json_object_get(latest_info, "model");
        const badge_json_t *model_id = badge_json_object_get(latest_info, "modelID");
        const badge_json_t *model_id2 = badge_json_object_get(latest_info, "modelId");
        const badge_json_t *part;

        if (agent == NULL || agent[0] == '\0') {
            agent = mode;
        }
        if (agent != NULL) {
            copy_sanitized_value(agent, out->agent, sizeof(out->agent));
        }
        if (model != NULL) {
            model_name_from(model, out->model, sizeof(out->model));
        } else if (model_id != NULL) {
            model_name_from(model_id, out->model, sizeof(out->model));
        } else if (model_id2 != NULL) {
            model_name_from(model_id2, out->model, sizeof(out->model));
        }
        out->tokens = token_count_from(badge_json_object_get(latest_info, "tokens"));

        for (part = latest_parts; part != NULL; part = part->next) {
            const char *part_type;
            const char *name = NULL;
            char name_buffer[64];

            if (part->type != BADGE_JSON_OBJECT) {
                continue;
            }
            part_type = json_string_field(part, "type");
            if (part_type == NULL ||
                (strcmp(part_type, "tool") != 0 &&
                 strcmp(part_type, "tool-invocation") != 0 &&
                 strcmp(part_type, "tool-call") != 0)) {
                continue;
            }
            name = json_string_field(part, "name");
            if (name == NULL || name[0] == '\0') {
                name = json_string_field(part, "tool");
            }
            if (name == NULL || name[0] == '\0') {
                name = json_string_field(part, "toolName");
            }
            if (name == NULL || name[0] == '\0') {
                const badge_json_t *invocation = badge_json_object_get(part, "toolInvocation");
                if (invocation != NULL && invocation->type == BADGE_JSON_OBJECT) {
                    name = json_string_field(invocation, "toolName");
                }
            }
            if (name != NULL && name[0] != '\0') {
                snprintf(name_buffer, sizeof(name_buffer), "%s", name);
                copy_sanitized_value(name_buffer, out->tool, sizeof(out->tool));
            }
        }
    }
    badge_json_free(root);
    return true;
}

typedef struct {
    char id[BADGE_ID_MAX];
    double updated;
} ranked_session_t;

static bool id_valid(const char *id)
{
    return id != NULL && id[0] != '\0' && strlen(id) < BADGE_ID_MAX;
}

bool badge_opencode_select_sessions(const char *sessions, size_t length,
                                    char ids[BADGE_OC_DETAIL_MAX][BADGE_ID_MAX], size_t *count)
{
    badge_json_t *root;
    const badge_json_t *session;
    ranked_session_t top[BADGE_OC_DETAIL_MAX];
    size_t top_count = 0U;
    size_t i;

    if (count == NULL || ids == NULL || sessions == NULL || length == 0U) {
        return false;
    }
    *count = 0U;
    memset(top, 0, sizeof(top));
    root = badge_json_parse(sessions, length);
    if (root == NULL || root->type != BADGE_JSON_ARRAY) {
        badge_json_free(root);
        return false;
    }
    for (session = badge_json_array_first(root); session != NULL; session = session->next) {
        const char *id;
        double updated;
        size_t insert_at;

        if (session->type != BADGE_JSON_OBJECT) {
            continue;
        }
        id = json_string_field(session, "id");
        if (!id_valid(id)) {
            continue;
        }
        updated = timestamp_seconds(badge_json_object_get(session, "time") != NULL &&
                                            badge_json_object_get(session, "time")->type ==
                                                BADGE_JSON_OBJECT
                                        ? badge_json_object_get(
                                              badge_json_object_get(session, "time"), "updated")
                                        : NULL);
        if (updated <= 0.0) {
            updated = time_from_object(session);
        }
        insert_at = top_count;
        while (insert_at > 0U && updated > top[insert_at - 1U].updated) {
            --insert_at;
        }
        if (insert_at >= BADGE_OC_DETAIL_MAX) {
            continue;
        }
        if (top_count < BADGE_OC_DETAIL_MAX) {
            ++top_count;
        }
        for (i = top_count - 1U; i > insert_at; --i) {
            top[i] = top[i - 1U];
        }
        memset(&top[insert_at], 0, sizeof(top[insert_at]));
        snprintf(top[insert_at].id, sizeof(top[insert_at].id), "%s", id);
        top[insert_at].updated = updated;
    }
    badge_json_free(root);
    for (i = 0; i < top_count; ++i) {
        memcpy(ids[i], top[i].id, BADGE_ID_MAX);
    }
    *count = top_count;
    return true;
}

static int status_code_for(const badge_json_t *statuses, const char *session_id)
{
    const badge_json_t *status;
    const char *type = NULL;

    if (statuses == NULL || statuses->type != BADGE_JSON_OBJECT || session_id == NULL) {
        return 0;
    }
    status = badge_json_object_get(statuses, session_id);
    if (status == NULL) {
        return 0;
    }
    if (status->type == BADGE_JSON_OBJECT) {
        type = json_string_field(status, "type");
    } else if (status->type == BADGE_JSON_STRING) {
        type = badge_json_string(status);
    }
    if (type == NULL) {
        return 0;
    }
    if (strcmp(type, "busy") == 0) {
        return BADGE_SESSION_BUSY;
    }
    if (strcmp(type, "retry") == 0) {
        return BADGE_SESSION_RETRY;
    }
    return BADGE_SESSION_IDLE;
}

static const badge_oc_detail_t *find_detail(const badge_oc_detail_t *details, size_t count,
                                            const char *session_id)
{
    size_t i;

    if (details == NULL || session_id == NULL) {
        return NULL;
    }
    for (i = 0; i < count; ++i) {
        if (strcmp(details[i].session_id, session_id) == 0) {
            return &details[i];
        }
    }
    return NULL;
}

static void apply_session_detail(const badge_json_t *session, const badge_oc_detail_t *detail,
                                 badge_session_t *out)
{
    char fallback_agent[BADGE_AGENT_MAX];
    char fallback_model[BADGE_MODEL_MAX];
    uint32_t fallback_tokens;

    memset(fallback_agent, 0, sizeof(fallback_agent));
    memset(fallback_model, 0, sizeof(fallback_model));
    fallback_tokens = 0U;

    if (detail != NULL) {
        copy_sanitized_value(detail->agent, out->agent, sizeof(out->agent));
        copy_sanitized_value(detail->model, out->model, sizeof(out->model));
        copy_sanitized_value(detail->tool, out->tool, sizeof(out->tool));
        out->tokens = detail->tokens;
    }
    if (out->agent[0] == '\0') {
        const char *agent = json_string_field(session, "agent");
        if (agent != NULL) {
            copy_sanitized_value(agent, fallback_agent, sizeof(fallback_agent));
            snprintf(out->agent, sizeof(out->agent), "%s", fallback_agent);
        }
    }
    if (out->model[0] == '\0') {
        const badge_json_t *model = badge_json_object_get(session, "model");
        if (model != NULL) {
            model_name_from(model, fallback_model, sizeof(fallback_model));
            snprintf(out->model, sizeof(out->model), "%s", fallback_model);
        }
    }
    if (out->tokens == 0U) {
        fallback_tokens = token_count_from(badge_json_object_get(session, "tokens"));
        out->tokens = fallback_tokens;
    }
}

static void fill_prompt_from_permission(const badge_json_t *permission, badge_prompt_t *out,
                                        size_t index)
{
    const char *id = json_string_field(permission, "id");
    const char *session_id = json_string_field(permission, "sessionID");
    const char *permission_name = json_string_field(permission, "permission");
    const badge_json_t *patterns = badge_json_object_get(permission, "patterns");
    const char *pattern = NULL;
    char title[128];
    char id_buffer[32];

    if (id == NULL || id[0] == '\0') {
        snprintf(id_buffer, sizeof(id_buffer), "per%u", (unsigned)index);
        id = id_buffer;
    }
    if (permission_name == NULL || permission_name[0] == '\0') {
        permission_name = "permission";
    }
    if (patterns != NULL && patterns->type == BADGE_JSON_ARRAY) {
        pattern = badge_json_string(badge_json_array_first(patterns));
    }
    if (pattern != NULL && pattern[0] != '\0') {
        snprintf(title, sizeof(title), "%s %s", permission_name, pattern);
    } else {
        snprintf(title, sizeof(title), "%s", permission_name);
    }
    copy_sanitized_value(id, out->id, sizeof(out->id));
    copy_sanitized_value(session_id != NULL ? session_id : "", out->session_id,
                         sizeof(out->session_id));
    copy_sanitized_value(title, out->title, sizeof(out->title));
    out->kind = BADGE_PROMPT_PERMISSION;
    out->id[sizeof(out->id) - 1U] = '\0';
}

static void fill_prompt_from_question(const badge_json_t *question, badge_prompt_t *out,
                                      size_t index)
{
    const char *id = json_string_field(question, "id");
    const char *session_id = json_string_field(question, "sessionID");
    const badge_json_t *questions = badge_json_object_get(question, "questions");
    const badge_json_t *first = NULL;
    const char *title = NULL;
    char id_buffer[32];

    if (id == NULL || id[0] == '\0') {
        snprintf(id_buffer, sizeof(id_buffer), "que%u", (unsigned)index);
        id = id_buffer;
    }
    if (questions != NULL && questions->type == BADGE_JSON_ARRAY) {
        first = badge_json_array_first(questions);
        if (first != NULL && first->type != BADGE_JSON_OBJECT) {
            first = NULL;
        }
    }
    if (first != NULL) {
        title = json_string_field(first, "question");
        if (title == NULL || title[0] == '\0') {
            title = json_string_field(first, "header");
        }
    }
    if (title == NULL || title[0] == '\0') {
        title = "Question";
    }
    copy_sanitized_value(id, out->id, sizeof(out->id));
    copy_sanitized_value(session_id != NULL ? session_id : "", out->session_id,
                         sizeof(out->session_id));
    copy_sanitized_value(title, out->title, sizeof(out->title));
    out->kind = BADGE_PROMPT_QUESTION;
    out->id[sizeof(out->id) - 1U] = '\0';
}

typedef struct {
    badge_session_t session;
    double sort_updated;
    char version[BADGE_VERSION_MAX];
} top_session_t;

static void insert_top_session(top_session_t top[BADGE_SESSION_MAX], size_t *count,
                               const top_session_t *candidate)
{
    size_t insert_at = *count;
    size_t i;

    while (insert_at > 0U && candidate->sort_updated > top[insert_at - 1U].sort_updated) {
        --insert_at;
    }
    if (insert_at >= BADGE_SESSION_MAX) {
        return;
    }
    if (*count < BADGE_SESSION_MAX) {
        ++*count;
    }
    for (i = *count - 1U; i > insert_at; --i) {
        top[i] = top[i - 1U];
    }
    top[insert_at] = *candidate;
}

bool badge_opencode_build_snapshot(const char *sessions, size_t sessions_len,
                                   const char *statuses_text, size_t statuses_len,
                                   const char *permissions_text, size_t permissions_len,
                                   const char *questions_text, size_t questions_len,
                                   const badge_oc_detail_t *details, size_t detail_count,
                                   uint32_t seq, uint32_t now_unix, const char *host,
                                   badge_snapshot_t *out)
{
    badge_json_t *sessions_root = NULL;
    badge_json_t *statuses_root = NULL;
    badge_json_t *permissions_root = NULL;
    badge_json_t *questions_root = NULL;
    const badge_json_t *session;
    const badge_json_t *permission;
    const badge_json_t *question;
    top_session_t top[BADGE_SESSION_MAX];
    size_t top_count = 0U;
    uint32_t total_sessions = 0U;
    uint32_t busy_count = 0U;
    uint32_t total_tokens = 0U;

    if (out == NULL || sessions == NULL || sessions_len == 0U) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    memset(top, 0, sizeof(top));
    sessions_root = badge_json_parse(sessions, sessions_len);
    if (sessions_root == NULL || sessions_root->type != BADGE_JSON_ARRAY) {
        goto fail;
    }
    if (statuses_text != NULL && statuses_len > 0U) {
        statuses_root = badge_json_parse(statuses_text, statuses_len);
    }
    if (permissions_text != NULL && permissions_len > 0U) {
        permissions_root = badge_json_parse(permissions_text, permissions_len);
    }
    if (questions_text != NULL && questions_len > 0U) {
        questions_root = badge_json_parse(questions_text, questions_len);
    }

    for (session = badge_json_array_first(sessions_root); session != NULL;
         session = session->next) {
        const char *id;
        const char *title;
        const char *version;
        const badge_oc_detail_t *detail;
        top_session_t candidate;
        int state;
        double updated_s;
        uint32_t session_tokens;

        if (session->type != BADGE_JSON_OBJECT) {
            continue;
        }
        ++total_sessions;
        id = json_string_field(session, "id");
        state = status_code_for(statuses_root, id != NULL ? id : "");
        if (state == BADGE_SESSION_BUSY || state == BADGE_SESSION_RETRY) {
            ++busy_count;
        }
        memset(&candidate, 0, sizeof(candidate));
        candidate.sort_updated = time_from_object(session);
        updated_s = candidate.sort_updated;
        title = json_string_field(session, "title");
        if (title == NULL || title[0] == '\0') {
            title = json_string_field(session, "slug");
        }
        if (title == NULL || title[0] == '\0') {
            title = id != NULL ? id : "";
        }
        copy_sanitized_value(id != NULL ? id : "", candidate.session.id,
                             sizeof(candidate.session.id));
        copy_sanitized_value(title, candidate.session.title,
                             sizeof(candidate.session.title));
        candidate.session.state = (uint8_t)state;
        candidate.session.updated_unix = updated_s > 0.0 ? (uint32_t)updated_s : 0U;
        candidate.session.age_s =
            (updated_s > 0.0 && (double)now_unix > updated_s)
                ? (uint32_t)((double)now_unix - updated_s)
                : 0U;
        detail = find_detail(details, detail_count, id);
        apply_session_detail(session, detail, &candidate.session);
        session_tokens = candidate.session.tokens;
        if (session_tokens > 0U && total_tokens <= UINT32_MAX - session_tokens) {
            total_tokens += session_tokens;
        }
        version = json_string_field(session, "version");
        if (version != NULL) {
            copy_sanitized_value(version, candidate.version, sizeof(candidate.version));
        }
        insert_top_session(top, &top_count, &candidate);
    }

    out->seq = seq;
    out->host_time = now_unix;
    copy_sanitized_value(host != NULL ? host : "", out->host, sizeof(out->host));
    if (top_count > 0U) {
        snprintf(out->oc_version, sizeof(out->oc_version), "%s", top[0].version);
    }
    out->total_sessions = total_sessions;
    out->busy_count = busy_count;
    out->idle_count = total_sessions > busy_count ? total_sessions - busy_count : 0U;
    out->total_tokens = total_tokens;
    out->session_count = (uint8_t)top_count;
    for (size_t i = 0; i < top_count; ++i) {
        out->sessions[i] = top[i].session;
    }
    /* If the most recent top session has no version, search the others. */
    if (out->oc_version[0] == '\0') {
        for (size_t i = 1U; i < top_count; ++i) {
            if (top[i].version[0] != '\0') {
                snprintf(out->oc_version, sizeof(out->oc_version), "%s", top[i].version);
                break;
            }
        }
    }

    if (permissions_root != NULL && permissions_root->type == BADGE_JSON_ARRAY) {
        for (permission = badge_json_array_first(permissions_root);
             permission != NULL && out->prompt_count < BADGE_PROMPT_MAX;
             permission = permission->next) {
            if (permission->type != BADGE_JSON_OBJECT) {
                continue;
            }
            fill_prompt_from_permission(permission, &out->prompts[out->prompt_count],
                                        out->prompt_count);
            ++out->prompt_count;
        }
    }
    if (questions_root != NULL && questions_root->type == BADGE_JSON_ARRAY) {
        for (question = badge_json_array_first(questions_root);
             question != NULL && out->prompt_count < BADGE_PROMPT_MAX;
             question = question->next) {
            if (question->type != BADGE_JSON_OBJECT) {
                continue;
            }
            fill_prompt_from_question(question, &out->prompts[out->prompt_count],
                                      out->prompt_count);
            ++out->prompt_count;
        }
    }
    if (out->prompt_count > 0U) {
        out->overall = BADGE_OVERALL_WAITING;
    } else if (busy_count > 0U) {
        out->overall = BADGE_OVERALL_WORKING;
    } else {
        out->overall = BADGE_OVERALL_IDLE;
    }

    badge_json_free(questions_root);
    badge_json_free(permissions_root);
    badge_json_free(statuses_root);
    badge_json_free(sessions_root);
    return true;

fail:
    badge_json_free(questions_root);
    badge_json_free(permissions_root);
    badge_json_free(statuses_root);
    badge_json_free(sessions_root);
    memset(out, 0, sizeof(*out));
    return false;
}

static bool month_number(const char *month, int *out)
{
    static const char *const months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    };
    size_t i;

    for (i = 0; i < 12U; ++i) {
        if (strncmp(month, months[i], 3U) == 0) {
            *out = (int)i + 1;
            return true;
        }
    }
    return false;
}

static bool days_from_civil(int year, int month, int day, int64_t *days)
{
    int64_t y = year;
    int64_t era;
    int64_t yoe;
    int64_t doy;
    int64_t doe;

    if (month <= 2) {
        --y;
    }
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    *days = era * 146097 + doe - 719468;
    return true;
}

bool badge_opencode_parse_http_date(const char *value, uint32_t *unix_time)
{
    const char *comma;
    const char *p;
    int day = 0;
    int year = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    int month = 0;
    char month_text[4];
    int64_t days;
    int64_t result;

    if (value == NULL || unix_time == NULL) {
        return false;
    }
    comma = strchr(value, ',');
    if (comma == NULL) {
        return false;
    }
    p = comma + 1;
    while (*p == ' ') {
        ++p;
    }
    if (sscanf(p, "%d %3s %d %d:%d:%d", &day, month_text, &year, &hour, &minute,
               &second) != 6) {
        return false;
    }
    if (!month_number(month_text, &month) || month < 1 || month > 12 || day < 1 ||
        day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
        second > 60) {
        return false;
    }
    days_from_civil(year, month, day, &days);
    result = days * 86400 + hour * 3600 + minute * 60 + second;
    if (result < 0 || result > (int64_t)UINT32_MAX) {
        return false;
    }
    *unix_time = (uint32_t)result;
    return true;
}

static const char base64_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool badge_opencode_basic_auth(const char *password, char *out, size_t capacity)
{
    static const char prefix[] = "opencode:";
    size_t prefix_len = sizeof(prefix) - 1U;
    size_t password_len = password != NULL ? strlen(password) : 0U;
    size_t input_len = prefix_len + password_len;
    size_t encoded_len = ((input_len + 2U) / 3U) * 4U;
    size_t out_pos = 0U;
    size_t i;

    if (out == NULL || capacity < 6U + encoded_len + 1U) {
        return false;
    }
    memcpy(out, "Basic ", 6U);
    out_pos = 6U;
    for (i = 0; i < input_len; i += 3U) {
        unsigned value = 0U;
        size_t remaining = input_len - i;
        size_t j;

        for (j = 0; j < 3U; ++j) {
            unsigned byte = 0U;
            if (j < remaining) {
                size_t index = i + j;
                byte = index < prefix_len
                           ? (unsigned char)prefix[index]
                           : (unsigned char)password[index - prefix_len];
            }
            value = (value << 8) | byte;
        }
        out[out_pos++] = base64_alphabet[(value >> 18) & 0x3fU];
        out[out_pos++] = base64_alphabet[(value >> 12) & 0x3fU];
        out[out_pos++] = remaining > 1U ? base64_alphabet[(value >> 6) & 0x3fU] : '=';
        out[out_pos++] = remaining > 2U ? base64_alphabet[value & 0x3fU] : '=';
    }
    out[out_pos] = '\0';
    return true;
}
