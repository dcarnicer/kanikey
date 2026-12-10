// MEM-31 per-host CA family: exact hosts, dot-suffixes, case, look-alike hosts
// that must not match, and an empty host (full set).
#include <unity.h>

#include "wk/CaPolicy.h"

using namespace kk;

static void test_ca_wanikani_exact_and_subdomains() {
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::WaniKani),
                      static_cast<int>(caFamilyForHost("api.wanikani.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::WaniKani),
                      static_cast<int>(caFamilyForHost("files.wanikani.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::WaniKani),
                      static_cast<int>(caFamilyForHost("wanikani.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::WaniKani),
                      static_cast<int>(caFamilyForHost("a.b.wanikani.com")));
}

static void test_ca_github_exact_and_suffixes() {
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("github.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("release-assets.githubusercontent.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("objects.githubusercontent.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("githubusercontent.com")));
}

static void test_ca_host_matching_ignores_case() {
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::WaniKani),
                      static_cast<int>(caFamilyForHost("API.WaniKani.COM")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("GitHub.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::GitHub),
                      static_cast<int>(caFamilyForHost("OBJECTS.GITHUBUSERCONTENT.COM")));
}

static void test_ca_look_alike_hosts_do_not_match() {
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("wanikani.com.evil.net")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("notgithub.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("evilwanikani.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("githubusercontent.com.evil.net")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("notgithubusercontent.com")));
}

static void test_ca_unknown_and_empty_hosts_use_all() {
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All), static_cast<int>(caFamilyForHost("")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("example.com")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("192.168.1.10")));
    TEST_ASSERT_EQUAL(static_cast<int>(CaFamily::All),
                      static_cast<int>(caFamilyForHost("wanikani.co")));
}

static void test_ca_verify_error_codes() {
    TEST_ASSERT_TRUE(isCertVerifyError(-0x2700));
    TEST_ASSERT_TRUE(isCertVerifyError(-0x7A00));
    // Connect errors that are not a certificate verdict do not retry.
    TEST_ASSERT_FALSE(isCertVerifyError(0));
    TEST_ASSERT_FALSE(isCertVerifyError(-1));
    TEST_ASSERT_FALSE(isCertVerifyError(-0x0010));
    TEST_ASSERT_FALSE(isCertVerifyError(-0x7200));
}

void run_ca_policy_tests() {
    RUN_TEST(test_ca_wanikani_exact_and_subdomains);
    RUN_TEST(test_ca_github_exact_and_suffixes);
    RUN_TEST(test_ca_host_matching_ignores_case);
    RUN_TEST(test_ca_look_alike_hosts_do_not_match);
    RUN_TEST(test_ca_unknown_and_empty_hosts_use_all);
    RUN_TEST(test_ca_verify_error_codes);
}
