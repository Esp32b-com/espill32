// Minimal QR encoder: version 3 (29x29), error correction L, byte mode, mask 0. Up to 53 bytes of text.
// Self-contained - no library needed.
#pragma once
#include <stdint.h>
#include <string.h>

#define QT_N 29
struct QrTiny { uint8_t m[QT_N][QT_N]; uint8_t f[QT_N][QT_N]; };

static inline uint8_t qt_mul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  while (b) { if (b & 1) r ^= a; a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x11D : 0)); b >>= 1; }
  return r;
}
static inline void qt_set(QrTiny& q, int x, int y, bool d) { q.m[y][x] = d; q.f[y][x] = 1; }

// returns false if the text is too long
static bool qrTinyEncode(const char* text, QrTiny& q) {
  const int DATA = 55, ECC = 15;
  int len = (int)strlen(text);
  if (len > 53) return false;
  memset(&q, 0, sizeof(q));

  // ---- data codewords
  uint8_t cw[DATA + ECC]; memset(cw, 0, sizeof(cw));
  int bp = 0;
  auto put = [&](uint32_t v, int n) { for (int i = n - 1; i >= 0; i--, bp++) if ((v >> i) & 1) cw[bp >> 3] |= (uint8_t)(0x80 >> (bp & 7)); };
  put(4, 4); put((uint32_t)len, 8);
  for (int i = 0; i < len; i++) put((uint8_t)text[i], 8);
  int cap = DATA * 8;
  int term = cap - bp; if (term > 4) term = 4; bp += term;       // terminator (zeros already there)
  bp = (bp + 7) & ~7;
  for (int i = bp >> 3, t = 0; i < DATA; i++, t++) cw[i] = (t & 1) ? 0x11 : 0xEC;

  // ---- Reed-Solomon
  uint8_t gen[ECC]; memset(gen, 0, sizeof(gen)); gen[ECC - 1] = 1;
  uint8_t root = 1;
  for (int i = 0; i < ECC; i++) {
    for (int j = 0; j < ECC; j++) { gen[j] = qt_mul(gen[j], root); if (j + 1 < ECC) gen[j] ^= gen[j + 1]; }
    root = qt_mul(root, 2);
  }
  uint8_t rem[ECC]; memset(rem, 0, sizeof(rem));
  for (int i = 0; i < DATA; i++) {
    uint8_t factor = cw[i] ^ rem[0];
    memmove(rem, rem + 1, ECC - 1); rem[ECC - 1] = 0;
    for (int j = 0; j < ECC; j++) rem[j] ^= qt_mul(gen[j], factor);
  }
  memcpy(cw + DATA, rem, ECC);

  // ---- function patterns
  for (int i = 0; i < QT_N; i++) { qt_set(q, 6, i, i % 2 == 0); qt_set(q, i, 6, i % 2 == 0); }
  const int fc[3][2] = {{3, 3}, {QT_N - 4, 3}, {3, QT_N - 4}};
  for (int k = 0; k < 3; k++)
    for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {
      int x = fc[k][0] + dx, y = fc[k][1] + dy;
      if (x < 0 || y < 0 || x >= QT_N || y >= QT_N) continue;
      int d = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
      qt_set(q, x, y, d != 2 && d != 4);
    }
  for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
    int d = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    qt_set(q, 22 + dx, 22 + dy, d != 1);
  }
  // format bits: ECC L (01), mask 0 (000)
  uint32_t fd = (1u << 3) | 0, fr = fd << 10;
  for (int i = 14; i >= 10; i--) if ((fr >> i) & 1) fr ^= 0x537u << (i - 10);
  uint32_t fb = ((fd << 10) | fr) ^ 0x5412u;
  auto fmtBit = [&](int i) { return ((fb >> i) & 1) != 0; };
  for (int i = 0; i <= 5; i++) qt_set(q, 8, i, fmtBit(i));
  qt_set(q, 8, 7, fmtBit(6)); qt_set(q, 8, 8, fmtBit(7)); qt_set(q, 7, 8, fmtBit(8));
  for (int i = 9; i < 15; i++) qt_set(q, 14 - i, 8, fmtBit(i));
  for (int i = 0; i < 8; i++) qt_set(q, QT_N - 1 - i, 8, fmtBit(i));
  for (int i = 8; i < 15; i++) qt_set(q, 8, QT_N - 15 + i, fmtBit(i));
  qt_set(q, 8, QT_N - 8, true);

  // ---- place data, zig-zag
  int idx = 0, total = (DATA + ECC) * 8;
  for (int right = QT_N - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int vert = 0; vert < QT_N; vert++)
      for (int j = 0; j < 2; j++) {
        int x = right - j;
        bool up = ((right + 1) & 2) == 0;
        int y = up ? QT_N - 1 - vert : vert;
        if (!q.f[y][x] && idx < total) { q.m[y][x] = (cw[idx >> 3] >> (7 - (idx & 7))) & 1; idx++; }
      }
  }
  // ---- mask 0
  for (int y = 0; y < QT_N; y++) for (int x = 0; x < QT_N; x++) if (!q.f[y][x] && ((x + y) % 2 == 0)) q.m[y][x] ^= 1;
  return true;
}
