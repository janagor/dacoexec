/* Host-only adapter. Compile against the reference header in the Nix shell. */
#define QOI_IMPLEMENTATION
#include <qoi.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
  if (argc != 3) { return 1; }
  qoi_desc desc;
  void *pixels = qoi_read(argv[1], &desc, 0);
  if (!pixels) { return 2; }
  size_t count = (size_t)desc.width * desc.height * desc.channels;
  int ok = qoi_write(argv[2], pixels, &desc) && fwrite(pixels, 1, count, stdout) == count;
  free(pixels);
  return ok ? 0 : 3;
}
