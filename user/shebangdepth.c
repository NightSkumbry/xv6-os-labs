#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int main(int argc, char *argv[])
{
  if (argc < 2) {
    fprintf(2, "usage: shebengdepth new_depth...\n");
    exit(1);
  }

  if (set_shebang_depth(atoi(argv[1])) < 0) {
    fprintf(2, "shebangdepth: invalid depth\n");
    exit(1);
  }

  exit(0);
}
