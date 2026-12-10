#pragma once
// Which embedded root CA set a TLS connection to a host uses (MEM-31). Pure
// helpers so the native tests can cover them; the platform code maps the family
// to the PEM pointer in platform/RootCerts.h.
#include <cstdint>
#include <string_view>

namespace kk {

enum class CaFamily : uint8_t {
    WaniKani,  // *.wanikani.com: kWaniKaniCaPem
    GitHub,    // github.com and *.githubusercontent.com: kGitHubCaPem
    All,       // any other host (custom catalog URLs), or an empty host: kRootCaPem
};

// The family for a host name. Matching is case-insensitive and by exact host or
// dot-suffix: "api.wanikani.com", "Files.WaniKani.com" and "wanikani.com" are
// WaniKani, but "wanikani.com.evil.net" and "notgithub.com" are not.
CaFamily caFamilyForHost(std::string_view host);

// Whether a connect error from WiFiClientSecure::lastError() is a certificate
// verification failure, the only error that retries with the full CA set. The
// values are the mbedTLS codes MBEDTLS_ERR_X509_CERT_VERIFY_FAILED (-0x2700) and
// MBEDTLS_ERR_SSL_BAD_CERTIFICATE (-0x7A00). Any other error (TCP, timeout,
// protocol) does not.
bool isCertVerifyError(int mbedtlsError);

}  // namespace kk
