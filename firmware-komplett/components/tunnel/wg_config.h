#pragma once
// Liest eine WireGuard-Konfiguration, wie sie im QR-Code oder in der .conf-Datei steht. Ohne ESPHome, damit sie sich
// am Rechner testen lässt (simulator/wg_config_test.cpp).

#include <strings.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace esphome::tunnel {

struct WgConfig {
  char address[16];      // eigene Adresse im Tunnel, IPv4
  char private_key[45];  // Base64
  char public_key[45];   // des Servers
  char preshared_key[45];
  char host[65];
  uint16_t port;
} __attribute__((packed));

/// Der Text hinter "name =", ohne Leerzeichen davor. Zeilenumbrüche sind nicht nötig: Beim Einfügen in ein einzeiliges
/// Feld in Home Assistant gehen sie verloren.
inline const char *wg_value(const std::string &text, const char *name) {
  const size_t len = strlen(name);
  for (size_t at = 0; at + len < text.size(); at++) {
    if (strncasecmp(text.c_str() + at, name, len) != 0)
      continue;
    // Auskommentierte Zeilen zählen nicht
    const size_t line = at == 0 ? std::string::npos : text.find_last_of("\r\n", at - 1);
    const size_t first = text.find_first_not_of(" \t", line == std::string::npos ? 0 : line + 1);
    if (text[first] == '#' || text[first] == ';')
      continue;
    const char *p = text.c_str() + at + len;
    while (*p == ' ' || *p == '\t')
      p++;
    if (*p != '=')
      continue;
    p++;
    while (*p == ' ' || *p == '\t')
      p++;
    return p;
  }
  return nullptr;
}

/// Ein Schlüssel hat immer 44 Zeichen, das vorletzte trägt nur 4 Bit
inline bool wg_key(const char *from, char *to) {
  if (from == nullptr || strnlen(from, 44) < 44 || from[43] != '=' || strchr("AEIMQUYcgkosw048", from[42]) == nullptr)
    return false;
  for (int i = 0; i < 43; i++) {
    if (!isalnum((unsigned char) from[i]) && from[i] != '+' && from[i] != '/')
      return false;
  }
  memcpy(to, from, 44);
  to[44] = '\0';
  return true;
}

/// Die erste IPv4-Adresse in einer Liste wie "fd00::2/128, 10.0.0.2/32"
inline bool wg_ipv4(const char *from, char *to) {
  while (from != nullptr && *from != '\0' && *from != '\n' && *from != '\r') {
    unsigned part[4];
    int used = 0;
    if (sscanf(from, "%3u.%3u.%3u.%3u%n", &part[0], &part[1], &part[2], &part[3], &used) == 4 && part[0] < 256 &&
        part[1] < 256 && part[2] < 256 && part[3] < 256 && part[0] != 0) {
      snprintf(to, 16, "%u.%u.%u.%u", part[0], part[1], part[2], part[3]);
      return true;
    }
    from = strpbrk(from, ",\r\n");
    if (from == nullptr || *from != ',')
      return false;
    from++;
    while (*from == ' ' || *from == '\t')
      from++;
  }
  return false;
}

inline bool wg_endpoint(const char *from, char *host, uint16_t *port) {
  if (from == nullptr)
    return false;
  size_t len = 0;
  while (isalnum((unsigned char) from[len]) || from[len] == '.' || from[len] == '-')
    len++;
  if (len == 0 || len > 64 || from[len] != ':')
    return false;
  const unsigned long number = strtoul(from + len + 1, nullptr, 10);
  if (number == 0 || number > 65535)
    return false;
  memcpy(host, from, len);
  host[len] = '\0';
  *port = number;
  return true;
}

inline bool wg_parse(const std::string &text, WgConfig &out) {
  out = WgConfig{};
  uint16_t port = 0;
  if (!wg_key(wg_value(text, "PrivateKey"), out.private_key) || !wg_key(wg_value(text, "PublicKey"), out.public_key) ||
      !wg_ipv4(wg_value(text, "Address"), out.address) ||
      !wg_endpoint(wg_value(text, "Endpoint"), out.host, &port))
    return false;
  out.port = port;
  const char *preshared = wg_value(text, "PresharedKey");
  return preshared == nullptr || wg_key(preshared, out.preshared_key);
}

}  // namespace esphome::tunnel
