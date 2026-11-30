#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/param.h"
#include "user/user.h"

static void
fail(const char *name, const char *msg)
{
  printf("FAIL [%s]: %s\n", name, msg);
  exit(1);
}

static void
write_script(const char *path, const char *content)
{
  int fd = open(path, O_CREATE | O_WRONLY | O_TRUNC);
  if (fd < 0) {
    printf("FATAL: cannot create %s\n", path);
    exit(1);
  }
  int len = strlen(content);
  if (write(fd, content, len) != len) {
    printf("FATAL: cannot write %s\n", path);
    exit(1);
  }
  close(fd);
}

// Runs exec(path, argv) in a child with stdout redirected to a pipe.
// Verifies expected exit status and (if expected_out != 0) exact stdout.
static void
run_case(const char *name, const char *path, char **argv, int expect_ok,
         const char *expected_out)
{
  int p[2];
  if (pipe(p) < 0)
    fail(name, "pipe failed");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");

  if (pid == 0) {
    close(p[0]);
    close(1);
    dup(p[1]);
    close(p[1]);

    exec(path, argv);
    exit(127); // exec failed
  }

  close(p[1]);
  char out[256];
  int total = 0;
  int n;
  while (total < (int)sizeof(out) - 1 &&
         (n = read(p[0], out + total, sizeof(out) - 1 - total)) > 0) {
    total += n;
  }
  out[total] = '\0';
  close(p[0]);

  int status = 0;
  wait(&status);

  if (expect_ok && status != 0) {
    printf("FAIL [%s]: expected exit 0, got %d (out='%s')\n", name, status,
           out);
    exit(1);
  }
  if (!expect_ok && status == 0) {
    printf("FAIL [%s]: expected exec failure, but succeeded (out='%s')\n", name,
           out);
    exit(1);
  }
  if (expected_out != 0 && strcmp(out, expected_out) != 0) {
    printf("FAIL [%s]: expected '%s', got '%s'\n", name, expected_out, out);
    exit(1);
  }

  printf("OK [%s]\n", name);
}

int
main(void)
{
  printf("shebangtest: start\n");

  // 1. Basic shebang without optional argument
  write_script("shb_basic", "#!/echo\nbody\n");
  char *a1[] = {"shb_basic", "a", "b", 0};
  run_case("basic", "shb_basic", a1, 1, "shb_basic a b\n");

  // 2. Shebang with optional argument
  write_script("shb_opt", "#!/echo opt1\nbody\n");
  char *a2[] = {"shb_opt", "x", 0};
  run_case("with_opt_arg", "shb_opt", a2, 1, "opt1 shb_opt x\n");

  // 3. Leading spaces, multiple blanks, and CRLF (\r\n)
  write_script("shb_crlf", "#!   /echo   flag  \r\n");
  char *a3[] = {"shb_crlf", 0};
  run_case("spaces_and_crlf", "shb_crlf", a3, 1, "flag shb_crlf\n");

  // 4. Short one-liner without trailing newline (< 64 bytes ELF header)
  write_script("shb_short", "#!/echo");
  char *a4[] = {"shb_short", 0};
  run_case("short_no_newline", "shb_short", a4, 1, "shb_short\n");

  // 5. Nested shebang chain (depth = 2)
  write_script("shb_c2", "#!/echo a2\n");
  write_script("shb_c1", "#!/shb_c2 a1\n");
  char *a5[] = {"shb_c1", "arg", 0};
  run_case("nested_chain", "shb_c1", a5, 1, "a2 /shb_c2 a1 shb_c1 arg\n");

  // 6. Missing interpreter
  write_script("shb_missing", "#!/no_such_bin\n");
  char *a6[] = {"shb_missing", 0};
  run_case("bad_missing_interp", "shb_missing", a6, 0, 0);

  // 7. Empty interpreter line
  write_script("shb_empty", "#!   \n");
  char *a7[] = {"shb_empty", 0};
  run_case("bad_empty_interp", "shb_empty", a7, 0, 0);

  // 8. Self-loop (must fail cleanly without kernel panic)
  write_script("shb_loop", "#!/shb_loop\n");
  char *a8[] = {"shb_loop", 0};
  run_case("bad_self_loop", "shb_loop", a8, 0, 0);

  // 9. Mutual loop A -> B -> A
  write_script("shb_la", "#!/shb_lb\n");
  write_script("shb_lb", "#!/shb_la\n");
  char *a9[] = {"shb_la", 0};
  run_case("bad_mutual_loop", "shb_la", a9, 0, 0);

  // 10. File too short ("#!")
  write_script("shb_tiny", "#!");
  char *a10[] = {"shb_tiny", 0};
  run_case("bad_too_short", "shb_tiny", a10, 0, 0);

  // 11. Too many arguments (exceeds MAXARG after prepending interp + opt + path)
  char *many[MAXARG];
  many[0] = "shb_opt";
  for (int i = 1; i < MAXARG - 1; i++)
    many[i] = "z";
  many[MAXARG - 1] = 0;
  run_case("bad_too_many_args", "shb_opt", many, 0, 0);

  // Cleanup temp scripts
  const char *tmp[] = {
      "shb_basic", "shb_opt",   "shb_crlf", "shb_short",
      "shb_c1",    "shb_c2",    "shb_missing", "shb_empty",
      "shb_loop",  "shb_la",    "shb_lb",   "shb_tiny",
  };
  for (int i = 0; i < (int)(sizeof(tmp) / sizeof(tmp[0])); i++)
    unlink(tmp[i]);

  printf("shebangtest: ALL PASSED\n");
  exit(0);
}
