// Host test for AgroSmart_NodeB/cloud_http.h
#include "mini_test.h"
#include "cloud_http.h"

TEST(success_codes_are_done)
{
    CHECK(cloud_classify(200) == CLOUD_DONE);
    CHECK(cloud_classify(201) == CLOUD_DONE);
    CHECK(cloud_classify(204) == CLOUD_DONE);
    CHECK(cloud_classify(409) == CLOUD_DONE);        // duplicate = already stored
}

TEST(network_problems_are_retried)
{
    CHECK(cloud_classify(-1) == CLOUD_RETRY);        // connection refused
    CHECK(cloud_classify(-11) == CLOUD_RETRY);       // read timeout
    CHECK(cloud_classify(0) == CLOUD_RETRY);
}

TEST(server_side_errors_are_retried)
{
    CHECK(cloud_classify(500) == CLOUD_RETRY);
    CHECK(cloud_classify(502) == CLOUD_RETRY);
    CHECK(cloud_classify(503) == CLOUD_RETRY);
    CHECK(cloud_classify(504) == CLOUD_RETRY);
}

TEST(throttling_and_timeouts_are_retried)
{
    CHECK(cloud_classify(408) == CLOUD_RETRY);
    CHECK(cloud_classify(425) == CLOUD_RETRY);
    CHECK(cloud_classify(429) == CLOUD_RETRY);
}

TEST(auth_errors_keep_the_backlog)
{
    CHECK(cloud_classify(401) == CLOUD_RETRY);
    CHECK(cloud_classify(403) == CLOUD_RETRY);
}

TEST(a_payload_the_server_rejects_for_good_is_dropped)
{
    CHECK(cloud_classify(400) == CLOUD_DROP);        // malformed JSON / unknown column
    CHECK(cloud_classify(404) == CLOUD_DROP);
    CHECK(cloud_classify(422) == CLOUD_DROP);
}

TEST(odd_codes_default_to_keeping_the_data)
{
    CHECK(cloud_classify(301) == CLOUD_RETRY);
    CHECK(cloud_classify(100) == CLOUD_RETRY);
    CHECK(cloud_classify(999) == CLOUD_RETRY);
}

int main()
{
    RUN(success_codes_are_done);
    RUN(network_problems_are_retried);
    RUN(server_side_errors_are_retried);
    RUN(throttling_and_timeouts_are_retried);
    RUN(auth_errors_keep_the_backlog);
    RUN(a_payload_the_server_rejects_for_good_is_dropped);
    RUN(odd_codes_default_to_keeping_the_data);
    return TEST_SUMMARY();
}
