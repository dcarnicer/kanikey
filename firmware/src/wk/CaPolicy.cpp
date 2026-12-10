#include "wk/CaPolicy.h"

#include <cstddef>

namespace kk {

namespace {

char lowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// True when `host` is `domain` or ends with "." + `domain`, ignoring case.
// `domain` is lower case.
bool hostIs(std::string_view host, std::string_view domain) {
    if (host.size() < domain.size()) return false;
    const size_t offset = host.size() - domain.size();
    if (offset > 0 && host[offset - 1] != '.') return false;
    for (size_t i = 0; i < domain.size(); ++i) {
        if (lowerAscii(host[offset + i]) != domain[i]) return false;
    }
    return true;
}

}  // namespace

CaFamily caFamilyForHost(std::string_view host) {
    if (host.empty()) return CaFamily::All;
    if (hostIs(host, "wanikani.com")) return CaFamily::WaniKani;
    if (hostIs(host, "github.com") || hostIs(host, "githubusercontent.com")) return CaFamily::GitHub;
    return CaFamily::All;
}

bool isCertVerifyError(int mbedtlsError) {
    return mbedtlsError == -0x2700 || mbedtlsError == -0x7A00;
}

}  // namespace kk
