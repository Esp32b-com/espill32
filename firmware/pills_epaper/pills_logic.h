// Pure helpers (no Arduino dependencies, so they can be tested on a computer).
#pragma once
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define PL_MAX_CELLS 6

struct Cell {
  char name[13];   // short ASCII label from the Pills tab
  char time[8];    // "07:52" or "-" (not registered today)
};

// What the sheet said about the wake that was just sent.
enum { PL_RES_NONE = 0, PL_RES_COUNTED = 1, PL_RES_DUP = 2, PL_RES_OUT = 3 };

// Parses  OK;DUP=0;RES=0;P=AM,07:52|PM,-
// Returns the number of cells (0..maxCells), or -1 when the text is not an OK reply.
static inline int plParse(const char* body, Cell* cells, int maxCells, int* result, int* hit) {
  *result = PL_RES_NONE;
  *hit = -1;
  if (!body || strncmp(body, "OK;", 3) != 0) return -1;
  const char* r = strstr(body, "RES=");
  if (r) {
    r += 4;
    if (isdigit((unsigned char)*r)) { *result = PL_RES_COUNTED; *hit = atoi(r); }
    else if (strncmp(r, "DUP", 3) == 0) *result = PL_RES_DUP;
    else if (strncmp(r, "OUT", 3) == 0) *result = PL_RES_OUT;
  }
  int n = 0;
  const char* p = strstr(body, "P=");
  // "P=" must start a field (after ';'), not be the tail of another field name
  while (p && p > body && *(p - 1) != ';') p = strstr(p + 1, "P=");
  if (!p) return 0;
  p += 2;
  while (*p && *p != ';' && *p != '\r' && *p != '\n' && n < maxCells) {
    int i = 0;
    while (*p && *p != ',' && *p != '|' && *p != ';' && *p != '\r' && *p != '\n') {
      if (i < (int)sizeof(cells[n].name) - 1) cells[n].name[i++] = *p;
      p++;
    }
    cells[n].name[i] = 0;
    strcpy(cells[n].time, "-");
    if (*p == ',') {
      p++;
      i = 0;
      while (*p && *p != '|' && *p != ';' && *p != '\r' && *p != '\n') {
        if (i < (int)sizeof(cells[n].time) - 1) cells[n].time[i++] = *p;
        p++;
      }
      cells[n].time[i] = 0;
    }
    n++;
    if (*p == '|') p++;
  }
  if (*hit >= n) *hit = -1;
  return n;
}

// Grid for the status strip at the bottom of the 200x200 screen.
struct PlLayout { int cols, rows, w, h, y0; };

static inline PlLayout plLayout(int n) {
  PlLayout L;
  if (n < 1) n = 1;
  if (n > PL_MAX_CELLS) n = PL_MAX_CELLS;
  L.cols = n <= 3 ? n : (n == 4 ? 2 : 3);
  L.rows = (n + L.cols - 1) / L.cols;
  L.w = 200 / L.cols;
  L.h = 32;
  L.y0 = 200 - L.rows * L.h;
  return L;
}

// Top-left corner and width of cell i (the last column takes the leftover pixels).
static inline void plCellPos(const PlLayout& L, int i, int* x, int* y, int* w) {
  int c = i % L.cols, r = i / L.cols;
  *x = c * L.w;
  *y = L.y0 + r * L.h;
  *w = (c == L.cols - 1) ? 200 - c * L.w : L.w;
}

// Characters of Font12 (7 px wide) that fit in a cell of width w.
static inline int plNameChars(int w) {
  int n = (w - 4) / 7;
  return n < 1 ? 1 : n;
}
