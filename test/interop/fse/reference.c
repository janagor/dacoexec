// Test-only driver for the pinned standalone FSE library.
#include <fse.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { capacity = 65536 };

static unsigned char plain[capacity];
static unsigned char body[capacity * 2];
static unsigned char restored[capacity];

static size_t read_file(char const *path, unsigned char *data, size_t limit)
{
  FILE *file = fopen(path, "rb");
  if (!file) { exit(1); }
  size_t size = fread(data, 1, limit, file);
  if (!feof(file) || ferror(file) || fclose(file)) { exit(1); }
  return size;
}

// The encoder under test uses this distribution on balanced binary data.
static size_t balanced(size_t size)
{
  for (size_t i = 0; i < size; ++i) {
    if (plain[i] > 1) { return 1; }
  }
  short const counts[] = { 512, 512 };
  FSE_CTable *table = FSE_createCTable(1, 10);
  if (!table || FSE_isError(FSE_buildCTable(table, counts, 1, 10))) { exit(1); }
  size_t header = FSE_writeNCount(body, sizeof(body), counts, 1, 10);
  if (FSE_isError(header)) { exit(1); }
  size_t stream = FSE_compress_usingCTable(body + header, sizeof(body) - header, plain, size, table);
  FSE_freeCTable(table);
  if (!stream || FSE_isError(stream)) { exit(1); }
  return header + stream;
}

int main(int argc, char **argv)
{
  if (argc != 4) { return 1; }
  size_t size = read_file(argv[2], plain, sizeof(plain));
  size_t length;
  if (!strcmp(argv[1], "verify")) {
    length = read_file(argv[3], body, sizeof(body));
  } else {
    length = !strcmp(argv[1], "balanced")
               ? balanced(size)
               : FSE_compress2(body, sizeof(body), plain, size, 255, (unsigned)atoi(argv[1]));
    if (FSE_isError(length)) { return 1; }
    // Never pass the incompressible and singleton sentinels to FSE_decompress.
    if (length <= 1) { return length == 0 ? 2 : 3; }
    FILE *file = fopen(argv[3], "wb");
    if (!file || fwrite(body, 1, length, file) != length || fclose(file)) { return 1; }
  }
  size_t decoded = FSE_decompress(restored, sizeof(restored), body, length);
  return FSE_isError(decoded) || decoded != size || memcmp(plain, restored, size) != 0;
}
