/* Command line entry point and interactive REPL for the C implementation of
 * Kartuli.
 *
 * Running ./kartuli without arguments (which is what a double-click in Finder
 * does for a native Unix executable on macOS) enters an interactive REPL.
 * `run`, `eval`, `examples`, `browser` and `render` keep the same contracts as
 * the former backend so the Panjara frontend can keep invoking ./kartuli. */
#include "kartuli.h"

#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#define KARTULI_NAME "Kartuli"

static const char *const EXAMPLES[][2] = {
    {"მაჩვენებლები",
     "მოდი p = ახალი([1, 2, 3])\nბეჭდვა(ჩატვირთვა(p))\nშენახვა(p, 99)\n"
     "ბეჭდვა(ჩატვირთვა(p))\nგათავისუფლება(p)\nბეჭდვა(\"გათავისუფლდა\")"},
    {"რეკურსია",
     "ფუნქცია fib(n)\n  თუ n < 2 მაშინ\n    დააბრუნე n\n  დასასრული\n"
     "  დააბრუნე fib(n - 1) + fib(n - 2)\nდასასრული\nბეჭდვა(fib(10))\n"
     "ცვლადი total = 0\nთითოეული i შიგნით დიაპაზონი(5) გააკეთე\n"
     "  total = total + i\nდასასრული\nბეჭდვა(total)\n"
     "თუ total > 5 მაშინ\n  ბეჭდვა(\"ok\")\nსხვა\n  ბეჭდვა(\"no\")\nდასასრული\n"},
    {"ფაილი",
     "მოდი raw = წაკითხვა(\"后端语言/示例/numbers.txt\")\nმოდი parts = split(raw, \"\\n\")\n"
     "ცვლადი total = 0\nთითოეული line შიგნით parts გააკეთე\n"
     "  თუ length(line) > 0 მაშინ\n    total = total + num(line)\n  დასასრული\n"
     "დასასრული\nბეჭდვა(total)\n"},
};

static void print_help(void) {
    puts(KARTULI_NAME " — general-purpose language (C implementation)");
    puts("Direct keywords and commands are written in ქართული.");
    puts("");
    puts("Usage (run from 后端语言/解释器/, or prefix the commands with that path):");
    puts("  kartuli                              start the interactive REPL");
    puts("  kartuli repl                         same as no arguments");
    puts("  kartuli run FILE                     execute a source file");
    puts("  kartuli eval 'SOURCE'                execute source text");
    puts("  kartuli examples                     list the embedded examples");
    puts("  kartuli --help                       show this help");
    puts("");
    puts("The interpreter is implemented entirely in C. Double-clicking the");
    puts("kartuli executable in Finder opens a terminal and starts the REPL.");
    puts("");
    puts("The browser is the separate frontend language Panjara (a self-drawn graphical window):");
    puts("  ./前端语言/浏览器/panjara               open the graphical browser window (from the repository root)");
    puts("  kartuli browser                       convenience alias for panjara browser");
    puts("  kartuli render --out FILE ...         convenience alias for panjara render ...");
    puts("  ./前端语言/浏览器/panjara --help        show frontend commands");
    puts("");
    puts("The REPL understands :help, :examples, :version, :clear and :exit (or :quit).");
    puts("Ctrl-D also leaves the REPL.  Multi-line blocks end with დასასრული.");
}

static void repl_help(void) {
    puts("REPL commands:");
    puts("  :help       show this help");
    puts("  :examples   list example names");
    puts("  :version    interpreter version");
    puts("  :clear      clear the current unfinished input buffer");
    puts("  :exit       leave the REPL (also :quit, Ctrl-D)");
    puts("");
    puts("Anything else is parsed as Kartuli source.  A block continues on the");
    puts("next line until დასასრული closes it; the continuation prompt is \"... \".");
    puts("A new input is a new top-level program: its error line numbers start at 1,");
    puts("while variables, functions and the manual heap persist across inputs.");
}

static void print_language_error(const Error *e) {
    fprintf(stderr, "Kartuli error [line %d]: %s\n", e->line, e->message);
}

/* -------------------------------------------------------------------------- */
/* Source/file handling                                                        */
/* -------------------------------------------------------------------------- */

static bool read_file_into_buf(const char *path, Buf *out, bool validate_utf8) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        int e = errno;
        fprintf(stderr, "cannot read '%s': %s (os error %d)\n", path, strerror(e), e);
        return false;
    }
    buf_init(out);
    char chunk[8192];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), f);
        if (n > 0) buf_append(out, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(f)) {
                int e = errno ? errno : EIO;
                fclose(f);
                fprintf(stderr, "cannot read '%s': %s (os error %d)\n", path,
                        strerror(e), e);
                buf_free(out);
                buf_init(out);
                return false;
            }
            break;
        }
    }
    fclose(f);
    if (validate_utf8 && !utf8_validate(out->data ? out->data : "", out->len)) {
        fprintf(stderr, "cannot read '%s': stream did not contain valid UTF-8\n", path);
        buf_free(out);
        buf_init(out);
        return false;
    }
    return true;
}

/* Print captured output, clear it, then report a runtime error.  Returns true
 * when execution completed without a language error. */
static bool finish_chunk(Runtime *rt, bool ok) {
    if (rt->output.len > 0) {
        fwrite(rt->output.data, 1, rt->output.len, stdout);
        fflush(stdout);
    }
    runtime_clear_output(rt);
    if (!ok) {
        print_language_error(&rt->err);
        fflush(stderr);
        return false;
    }
    return true;
}

static bool execute_source(Runtime *rt, const char *src, size_t len) {
    Error err;
    Program *prog = parse_source(&rt->arena, src, len, &err);
    if (!prog) {
        print_language_error(&err);
        return false;
    }
    bool ok = runtime_execute(rt, prog);
    return finish_chunk(rt, ok);
}

static int run_file(const char *path) {
    Buf src;
    if (!read_file_into_buf(path, &src, true)) return 1;
    Runtime *rt = runtime_new();
    bool ok = execute_source(rt, src.data ? src.data : "", src.len);
    buf_free(&src);
    runtime_free(rt);
    return ok ? 0 : 1;
}

static int eval_args(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: kartuli eval 'SOURCE'\n");
        return 2;
    }
    Buf src;
    buf_init(&src);
    for (int i = 2; i < argc; i++) {
        if (i > 2) buf_append_char(&src, ' ');
        buf_append_cstr(&src, argv[i]);
    }
    Runtime *rt = runtime_new();
    bool ok = execute_source(rt, src.data ? src.data : "", src.len);
    buf_free(&src);
    runtime_free(rt);
    return ok ? 0 : 1;
}

static void list_examples(void) {
    for (size_t i = 0; i < sizeof(EXAMPLES) / sizeof(EXAMPLES[0]); i++) {
        printf("%02zu  %s\n", i + 1, EXAMPLES[i][0]);
    }
}

/* -------------------------------------------------------------------------- */
/* Panjara delegation                                                          */
/* -------------------------------------------------------------------------- */

static bool file_is_executable(const char *path) {
    struct stat st;
    if (access(path, X_OK) != 0) return false;
    if (stat(path, &st) != 0) return false;
    return S_ISREG(st.st_mode) != 0;
}

static bool executable_directory(char *out, size_t cap) {
    char pathbuf[PATH_MAX * 2 + 1];
#ifdef __APPLE__
    uint32_t size = (uint32_t)sizeof(pathbuf);
    if (_NSGetExecutablePath(pathbuf, &size) != 0) return false;
#else
    ssize_t n = readlink("/proc/self/exe", pathbuf, sizeof(pathbuf) - 1);
    if (n <= 0) return false;
    pathbuf[n] = '\0';
#endif
    char resolved[PATH_MAX <= 2048 ? 2048 : PATH_MAX];
    if (!realpath(pathbuf, resolved)) {
        strncpy(resolved, pathbuf, sizeof(resolved) - 1);
        resolved[sizeof(resolved) - 1] = '\0';
    }
    char *slash = strrchr(resolved, '/');
    if (!slash) return false;
    if (slash == resolved) {
        if (cap < 2) return false;
        out[0] = '/';
        out[1] = '\0';
        return true;
    }
    *slash = '\0';
    if (strlen(resolved) + 1 > cap) return false;
    strcpy(out, resolved);
    return true;
}

static int delegate_to_panjara(const char *subcommand, int argc, char **argv) {
    char candidate[PATH_MAX + 64];
    bool have = false;
    const char *env_panjara = getenv("PANJARA");
    if (env_panjara && *env_panjara && file_is_executable(env_panjara)) {
        snprintf(candidate, sizeof(candidate), "%s", env_panjara);
        have = true;
    }
    if (!have) {
        char dir[PATH_MAX + 1];
        if (executable_directory(dir, sizeof(dir))) {
            snprintf(candidate, sizeof(candidate), "%s/panjara", dir);
            if (file_is_executable(candidate)) have = true;
            if (!have) {
                /* Repository layout: 前端语言/浏览器/panjara is two levels
                 * above 后端语言/解释器/kartuli. */
                snprintf(candidate, sizeof(candidate),
                         "%s/../../前端语言/浏览器/panjara", dir);
                if (file_is_executable(candidate)) have = true;
            }
        }
    }
    if (!have && file_is_executable("./panjara")) {
        snprintf(candidate, sizeof(candidate), "./panjara");
        have = true;
    }
    if (!have && file_is_executable("./前端语言/浏览器/panjara")) {
        snprintf(candidate, sizeof(candidate), "./前端语言/浏览器/panjara");
        have = true;
    }
    if (!have) {
        snprintf(candidate, sizeof(candidate), "panjara");
        have = true;
    }

    int n_rest = argc - 2 > 0 ? argc - 2 : 0;
    char **child_argv = malloc(((size_t)n_rest + 3) * sizeof(char *));
    if (!child_argv) {
        fputs("Kartuli: out of memory\n", stderr);
        return 2;
    }
    child_argv[0] = candidate;
    child_argv[1] = (char *)subcommand;
    for (int i = 0; i < n_rest; i++) child_argv[2 + i] = argv[2 + i];
    child_argv[2 + n_rest] = NULL;

    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "cannot launch the Panjara frontend ('%s'): %s\n", candidate,
                strerror(errno));
        free(child_argv);
        return 2;
    }
    if (pid == 0) {
        if (strchr(candidate, '/')) execv(candidate, child_argv);
        else execvp(candidate, child_argv);
        fprintf(stderr, "cannot launch the Panjara frontend ('%s'): %s\n", candidate,
                strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    free(child_argv);
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        return code == 127 ? 2 : code;
    }
    return 1;
}

/* -------------------------------------------------------------------------- */
/* Interactive REPL                                                           */
/* -------------------------------------------------------------------------- */

typedef enum ReplCommand {
    CMD_NONE,
    CMD_HANDLED,
    CMD_CLEAR,
    CMD_EXIT
} ReplCommand;

static ReplCommand repl_command(const char *line, bool tty) {
    const char *s = line;
    while (*s == ' ' || *s == '\t') s++;
    if (*s != ':') return CMD_NONE;
    s += 1;
    char word[32];
    size_t n = 0;
    while (*s && *s != ' ' && *s != '\t' && n + 1 < sizeof(word)) word[n++] = *s++;
    word[n] = '\0';
    while (*s == ' ' || *s == '\t') s++;
    if (strcmp(word, "help") == 0 || strcmp(word, "h") == 0 || strcmp(word, "?") == 0) {
        repl_help();
        return CMD_HANDLED;
    }
    if (strcmp(word, "exit") == 0 || strcmp(word, "quit") == 0 ||
        strcmp(word, "q") == 0) {
        return CMD_EXIT;
    }
    if (strcmp(word, "examples") == 0) {
        list_examples();
        return CMD_HANDLED;
    }
    if (strcmp(word, "version") == 0) {
        puts("Kartuli C interpreter 1.0 (interactive REPL)");
        return CMD_HANDLED;
    }
    if (strcmp(word, "clear") == 0) {
        return CMD_CLEAR;
    }
    (void)tty;
    fprintf(stderr, "unknown REPL command ':%s'\ntry :help\n", word);
    /* Signal that the line was consumed: an empty buffer stays empty. */
    return CMD_HANDLED;
}

static int repl(void) {
    bool tty = isatty(STDIN_FILENO) != 0;
    Runtime *rt = runtime_new();
    Buf chunk;
    buf_init(&chunk);
    char *line = NULL;
    size_t cap = 0;
    bool had_error = false;

    if (tty) {
        puts("Kartuli C 解释器 · 交互模式");
        puts("输入 Kartuli 语句后回车执行；输入 :help 查看帮助，:exit 退出（Ctrl-D）。");
        puts("多行块必须用 დასასრული 结束。");
        puts("");
        fflush(stdout);
    }

    for (;;) {
        if (tty) {
            fputs(chunk.len ? "... " : "kartuli› ", stdout);
            fflush(stdout);
        }
        ssize_t got = getline(&line, &cap, stdin);
        if (got < 0) {
            if (tty) fputc('\n', stdout);
            break;
        }
        while (got > 0 && (line[got - 1] == '\n' || line[got - 1] == '\r')) got -= 1;
        line[got] = '\0';

        const char *stripped = line;
        while (*stripped == ' ' || *stripped == '\t') stripped++;
        if (*stripped == ':') {
            ReplCommand cmd = repl_command(stripped, tty);
            if (cmd == CMD_EXIT) {
                /* An explicit exit always wins over an unfinished multi-line
                 * buffer; discard it instead of reporting it as an error at EOF. */
                chunk.len = 0;
                if (chunk.data) chunk.data[0] = '\0';
                break;
            }
            if (cmd == CMD_CLEAR) {
                chunk.len = 0;
                if (chunk.data) chunk.data[0] = '\0';
                runtime_clear_output(rt);
            }
            continue;
        }
        if (chunk.len == 0) {
            bool blank = true;
            for (size_t i = 0; i < (size_t)got; i++) {
                if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r' &&
                    line[i] != '\n') {
                    blank = false;
                    break;
                }
            }
            if (blank) continue;
        }
        if (chunk.len > 0) buf_append_char(&chunk, '\n');
        buf_append(&chunk, line, (size_t)got);

        Error err;
        Program *prog = parse_source(&rt->arena, chunk.data ? chunk.data : "",
                                     chunk.len, &err);
        if (!prog) {
            if (err.incomplete) {
                continue; /* wait for more input: block, bracket or operator */
            }
            print_language_error(&err);
            had_error = true;
            chunk.len = 0;
            if (chunk.data) chunk.data[0] = '\0';
            continue;
        }
        bool ok = runtime_execute(rt, prog);
        if (!finish_chunk(rt, ok)) had_error = true;
        chunk.len = 0;
        if (chunk.data) chunk.data[0] = '\0';
    }

    if (chunk.len > 0) {
        Error err;
        Program *prog = parse_source(&rt->arena, chunk.data ? chunk.data : "",
                                     chunk.len, &err);
        if (!prog) {
            print_language_error(&err);
            had_error = true;
        } else {
            if (!finish_chunk(rt, runtime_execute(rt, prog))) had_error = true;
        }
    }

    free(line);
    buf_free(&chunk);
    runtime_free(rt);
    return had_error ? 1 : 0;
}

/* -------------------------------------------------------------------------- */
/* main                                                                       */
/* -------------------------------------------------------------------------- */

static void setup_locale(void) {
    /* Use a UTF-8 ctype locale so Unicode case mapping and character classes
     * work for Georgian and other scripts.  C.UTF-8 / en_US.UTF-8 exist on
     * macOS and most Unix systems; the interpreter's own UTF-8 decoder does not
     * depend on the locale. */
    if (setlocale(LC_CTYPE, "en_US.UTF-8") == NULL &&
        setlocale(LC_CTYPE, "UTF-8") == NULL &&
        setlocale(LC_CTYPE, "C.UTF-8") == NULL) {
        setlocale(LC_CTYPE, "");
    }
}

int main(int argc, char **argv) {
    setup_locale();

    if (argc < 2) {
        return repl();
    }
    const char *cmd = argv[1];
    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0 ||
        strcmp(cmd, "help") == 0) {
        print_help();
        return 0;
    }
    if (strcmp(cmd, "--version") == 0 || strcmp(cmd, "version") == 0) {
        puts("Kartuli C interpreter 1.0");
        return 0;
    }
    if (strcmp(cmd, "repl") == 0 || strcmp(cmd, "-i") == 0 ||
        strcmp(cmd, "--interactive") == 0) {
        return repl();
    }
    if (strcmp(cmd, "run") == 0) {
        if (argc < 3) {
            fprintf(stderr, "usage: kartuli run FILE\n");
            return 2;
        }
        return run_file(argv[2]);
    }
    if (strcmp(cmd, "eval") == 0) {
        return eval_args(argc, argv);
    }
    if (strcmp(cmd, "examples") == 0) {
        list_examples();
        return 0;
    }
    if (strcmp(cmd, "browser") == 0) {
        return delegate_to_panjara("browser", argc, argv);
    }
    if (strcmp(cmd, "render") == 0) {
        return delegate_to_panjara("render", argc, argv);
    }
    fprintf(stderr, "unknown command '%s'\n", cmd);
    fprintf(stderr, "try: kartuli --help\n");
    return 2;
}
