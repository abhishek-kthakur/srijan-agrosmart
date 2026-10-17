#pragma once

#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
// cloud_http - what to do with an HTTP status code from the cloud REST API.
//
// Pure logic (no Arduino includes) so it is unit-tested on a PC.
//
// Why this exists: cloud_task leaves a record on the queue until the server confirms it. That is
// right for a dropped connection or a server hiccup, but a record the server REJECTS for good (bad
// JSON, unknown column, constraint violation) will be rejected again on every retry. Left alone it
// sits at the head of the queue forever and no newer data ever reaches the cloud.
//
// HTTP 409 needs the response body. PostgREST answers 409 both for "this row already exists"
// (Postgres error 23505: our retry after a lost reply, so the data IS stored) and for "a row this
// one points at is missing" (23503, a foreign-key violation: NOT stored). Treating every 409 as
// success silently discards data whenever, say, the farm profile row is missing in the database.
// ═══════════════════════════════════════════════════════════════════════════

enum CloudVerdict {
    CLOUD_DONE = 0,     // stored (or already stored): remove from the queue
    CLOUD_RETRY,        // transient problem: keep it and try again later
    CLOUD_DROP,         // permanent rejection: retrying cannot help, discard it (and log loudly)
    CLOUD_RETRY_FK      // a referenced row is missing: retry a bounded number of times, then drop
};

// `body` is the (possibly truncated) response text, or NULL if it could not be read. It is only
// consulted for status 409.
static inline CloudVerdict cloud_classify(int http_code, const char *body = 0)
{
    if (http_code >= 200 && http_code < 300) return CLOUD_DONE;
    if (http_code == 409) {
        if (body && strstr(body, "23503") != 0) return CLOUD_RETRY_FK;   // foreign-key violation
        return CLOUD_DONE;                                               // duplicate (or unknown): already there
    }
    if (http_code <= 0) return CLOUD_RETRY;                    // no connection / timeout / library error
    if (http_code == 408 || http_code == 425 || http_code == 429) return CLOUD_RETRY;
    // 401/403 usually mean a bad or expired key: that is fixable and affects every record, so keep the
    // data and keep trying rather than discarding a whole backlog.
    if (http_code == 401 || http_code == 403) return CLOUD_RETRY;
    if (http_code >= 400 && http_code < 500) return CLOUD_DROP;   // 400, 404, 422...: this payload is bad
    return CLOUD_RETRY;                                        // 5xx and anything unexpected
}
