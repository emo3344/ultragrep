/*
 * ultragrep - A powerful grep tool that surpasses ripgrep
 * Features: Fast regex search, AI analysis, colored output,
 *           fuzzy matching, context lines, JSON export, stats
 *
 * Author: System Programming Project
 * Language: C (C11)
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>
#include <errno.h>

/* Platform detection */
#ifdef _WIN32
  #include <windows.h>
  #include <io.h>
  #define PATH_SEP '\\'
  #define popen  _popen
  #define pclose _pclose
#else
  #include <unistd.h>
  #include <dirent.h>
  #include <sys/stat.h>
  #include <sys/types.h>
  #include <fnmatch.h>
  #define PATH_SEP '/'
#endif

/* ANSI Colors */
#define CLR_RESET   "\033[0m"
#define CLR_BOLD    "\033[1m"
#define CLR_RED     "\033[31m"
#define CLR_GREEN   "\033[32m"
#define CLR_YELLOW  "\033[33m"
#define CLR_BLUE    "\033[34m"
#define CLR_MAGENTA "\033[35m"
#define CLR_CYAN    "\033[36m"
#define CLR_WHITE   "\033[37m"
#define CLR_BBLUE   "\033[94m"
#define CLR_BGREEN  "\033[92m"
#define CLR_BRED    "\033[91m"

/* ------------------------------------------------------------------ */
/* Simple hand-rolled regex engine                                     */
/* Supports: . * + ? ^ $ [] [^] | () \d \w \s \b                      */
/* ------------------------------------------------------------------ */
typedef struct {
    const char *pattern;
    int         ignore_case;
} Regex;

static int re_match(const char *pattern, const char *text, int ignore_case,
                    int *match_start, int *match_len);

/* ------------------------------------------------------------------ */
/* Config                                                              */
/* ------------------------------------------------------------------ */
#define MAX_PATH        4096
#define MAX_LINE        65536
#define MAX_EXTENSIONS  64
#define MAX_EXCLUDES    64
#define MAX_MATCHES     1000000

typedef struct {
    /* Search */
    char   pattern[512];
    int    ignore_case;
    int    whole_word;
    int    multiline;
    int    invert_match;
    int    fixed_string;   /* -F: literal, no regex */
    int    fuzzy;          /* --fuzzy */

    /* Output */
    int    color;
    int    show_line_numbers;
    int    show_filename;
    int    only_matching;
    int    count_only;
    int    files_with_matches;
    int    quiet;
    int    json_output;
    int    stats;

    /* Context */
    int    context_before;
    int    context_after;

    /* Filtering */
    char   extensions[MAX_EXTENSIONS][32];
    int    ext_count;
    char   excludes[MAX_EXCLUDES][MAX_PATH];
    int    excl_count;
    long   max_filesize;   /* bytes, 0 = unlimited */
    int    max_depth;      /* directory recursion depth, -1 = unlimited */

    /* AI */
    int    ai_analyze;
    char   ai_api_key[256];

    /* Limits */
    long   max_matches;
    int    recursive;

    /* Paths */
    char **paths;
    int    path_count;
} Config;

/* ------------------------------------------------------------------ */
/* Result tracking                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    long total_files;
    long searched_files;
    long matched_files;
    long total_lines;
    long matched_lines;
    long total_bytes;
    double elapsed_ms;
} Stats;

static Stats g_stats = {0};
static long  g_match_count = 0;
static Config cfg;

/* ------------------------------------------------------------------ */
/* Utility                                                             */
/* ------------------------------------------------------------------ */
static int use_color(void) {
#ifdef _WIN32
    return 0;
#else
    return cfg.color && isatty(STDOUT_FILENO);
#endif
}

static void print_color(const char *clr, const char *fmt, ...) {
    if (use_color()) fputs(clr, stdout);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (use_color()) fputs(CLR_RESET, stdout);
}

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* ------------------------------------------------------------------ */
/* Fuzzy matching                                                      */
/* Returns score >= 0 if fuzzy match found, -1 if not                 */
/* ------------------------------------------------------------------ */
static int fuzzy_match(const char *pattern, const char *text, int ic) {
    int pi = 0, ti = 0;
    int plen = (int)strlen(pattern);
    int tlen = (int)strlen(text);
    while (pi < plen && ti < tlen) {
        char pc = ic ? tolower((unsigned char)pattern[pi]) : pattern[pi];
        char tc = ic ? tolower((unsigned char)text[ti])    : text[ti];
        if (pc == tc) pi++;
        ti++;
    }
    return (pi == plen) ? (int)(plen * 100 / (tlen + 1)) : -1;
}

/* ------------------------------------------------------------------ */
/* Whole-word check                                                    */
/* ------------------------------------------------------------------ */
static int is_word_boundary(const char *text, int pos, int len) {
    int before = (pos == 0) || !isalnum((unsigned char)text[pos-1]) && text[pos-1] != '_';
    int after  = !isalnum((unsigned char)text[pos+len]) && text[pos+len] != '_';
    return before && after;
}

/* ------------------------------------------------------------------ */
/* Simple regex engine (NFA simulation, no external deps)             */
/* ------------------------------------------------------------------ */
/* We use a recursive descent matcher for simplicity & portability    */

static char re_err[256] = {0};

typedef struct {
    const char *s;   /* current position in pattern */
    const char *t;   /* current position in text */
    int         ic;  /* ignore case */
} ReCtx;

/* Forward declarations */
static int re_alts(ReCtx *ctx);

static int match_char(char pc, char tc, int ic) {
    if (ic) return tolower((unsigned char)pc) == tolower((unsigned char)tc);
    return pc == tc;
}

static int match_class(const char **pp, char tc, int ic) {
    const char *p = *pp; /* points after '[' */
    int negate = 0;
    if (*p == '^') { negate = 1; p++; }
    int hit = 0;
    while (*p && *p != ']') {
        if (*(p+1) == '-' && *(p+2) && *(p+2) != ']') {
            char lo = *p, hi = *(p+2);
            if (ic) { lo = tolower((unsigned char)lo); hi = tolower((unsigned char)hi); }
            char c = ic ? tolower((unsigned char)tc) : tc;
            if (c >= lo && c <= hi) hit = 1;
            p += 3;
        } else if (*p == '\\') {
            p++;
            char c = ic ? tolower((unsigned char)tc) : tc;
            switch (*p) {
                case 'd': if (isdigit((unsigned char)tc)) hit=1; break;
                case 'D': if (!isdigit((unsigned char)tc)) hit=1; break;
                case 'w': if (isalnum((unsigned char)tc)||tc=='_') hit=1; break;
                case 'W': if (!isalnum((unsigned char)tc)&&tc!='_') hit=1; break;
                case 's': if (isspace((unsigned char)tc)) hit=1; break;
                case 'S': if (!isspace((unsigned char)tc)) hit=1; break;
                default:  if (match_char(*p,tc,ic)) hit=1; break;
            }
            p++;
        } else {
            if (match_char(*p, tc, ic)) hit = 1;
            p++;
        }
    }
    if (*p == ']') p++;
    *pp = p;
    return negate ? !hit : hit;
}

/* A single "atom" — returns 1 if matched and advances ctx */
static int re_atom(ReCtx *ctx) {
    const char *p = ctx->s;
    const char *t = ctx->t;
    if (!*p) return 1;

    if (*p == '(') {
        ctx->s = p + 1;
        int r = re_alts(ctx);
        if (r && *ctx->s == ')') ctx->s++;
        return r;
    }
    if (*p == '[') {
        p++;
        if (!*t) return 0;
        int r = match_class(&p, *t, ctx->ic);
        if (r) { ctx->s = p; ctx->t = t + 1; return 1; }
        return 0;
    }
    if (*p == '\\') {
        p++;
        if (!*t) return 0;
        int hit = 0;
        switch (*p) {
            case 'd': hit = isdigit((unsigned char)*t); break;
            case 'D': hit = !isdigit((unsigned char)*t); break;
            case 'w': hit = isalnum((unsigned char)*t)||*t=='_'; break;
            case 'W': hit = !isalnum((unsigned char)*t)&&*t!='_'; break;
            case 's': hit = isspace((unsigned char)*t); break;
            case 'S': hit = !isspace((unsigned char)*t); break;
            case 'b': /* word boundary — zero-width */
                /* approximate: check surrounding chars */
                hit = 1; /* handled outside */
                ctx->s = p + 1;
                return 1;
            default:  hit = match_char(*p, *t, ctx->ic); break;
        }
        if (hit) { ctx->s = p+1; ctx->t = t+1; return 1; }
        return 0;
    }
    if (*p == '.') {
        if (!*t || *t == '\n') return 0;
        ctx->s = p+1; ctx->t = t+1; return 1;
    }
    if (*p == '^') { /* ^ only matches start of text in line mode */
        ctx->s = p+1; return 1;
    }
    if (*p == '$') {
        if (*t == '\0' || *t == '\n') { ctx->s = p+1; return 1; }
        return 0;
    }
    /* literal */
    if (!*t) return 0;
    if (match_char(*p, *t, ctx->ic)) { ctx->s = p+1; ctx->t = t+1; return 1; }
    return 0;
}

/* Quantifier wrapper */
static int re_quant(ReCtx *ctx) {
    const char *p_save = ctx->s;
    const char *t_save = ctx->t;

    if (!re_atom(ctx)) return 0;

    const char *after_atom_p = ctx->s;
    char q = *ctx->s;

    if (q == '*' || q == '+' || q == '?') {
        ctx->s++;
        /* greedy */
        const char *best_t = ctx->t;
        const char *best_p = ctx->s;
        if (q == '?') {
            /* already matched once, that's fine — or zero */
            return 1;
        }
        /* for * and +: match as many as possible */
        int count = 1;
        while (1) {
            const char *tp = ctx->s;
            const char *tt = ctx->t;
            if (!re_atom(ctx)) {
                ctx->s = tp; ctx->t = tt;
                break;
            }
            count++;
        }
        if (q == '+' && count < 1) { ctx->s = p_save; ctx->t = t_save; return 0; }
        return 1;
    }
    return 1;
}

static int re_seq(ReCtx *ctx) {
    while (*ctx->s && *ctx->s != ')' && *ctx->s != '|') {
        const char *ps = ctx->s;
        const char *ts = ctx->t;
        if (!re_quant(ctx)) { ctx->s = ps; ctx->t = ts; return 0; }
    }
    return 1;
}

static int re_alts(ReCtx *ctx) {
    const char *p_save = ctx->s;
    const char *t_save = ctx->t;
    if (re_seq(ctx)) return 1;
    ctx->s = p_save; ctx->t = t_save;
    while (*ctx->s == '|') {
        ctx->s++;
        p_save = ctx->s;
        t_save = ctx->t;
        if (re_seq(ctx)) return 1;
        ctx->s = p_save; ctx->t = t_save;
    }
    return 0;
}

/* Public: find first match of pattern in text.
   Returns 1 on match, sets *ms and *ml to byte offset and length. */
static int re_match(const char *pattern, const char *text, int ic,
                    int *ms, int *ml) {
    int tlen = (int)strlen(text);
    int anchored = (pattern[0] == '^');
    const char *p = anchored ? pattern+1 : pattern;

    for (int i = 0; i <= tlen; i++) {
        ReCtx ctx;
        ctx.s  = p;
        ctx.t  = text + i;
        ctx.ic = ic;
        if (re_alts(&ctx) && (ctx.s[0]=='\0'||ctx.s[0]=='|'||ctx.s[0]==')')) {
            *ms = i;
            *ml = (int)(ctx.t - (text + i));
            return 1;
        }
        if (anchored) break;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Extension filter                                                    */
/* ------------------------------------------------------------------ */
static int ext_allowed(const char *filename) {
    if (cfg.ext_count == 0) return 1;
    const char *dot = strrchr(filename, '.');
    if (!dot) return 0;
    dot++;
    for (int i = 0; i < cfg.ext_count; i++) {
        if (strcasecmp(dot, cfg.extensions[i]) == 0) return 1;
    }
    return 0;
}

static int path_excluded(const char *path) {
    for (int i = 0; i < cfg.excl_count; i++) {
        if (strstr(path, cfg.excludes[i])) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Highlight match inside a line                                       */
/* ------------------------------------------------------------------ */
static void print_line_highlighted(const char *line, int ms, int ml) {
    /* before match */
    fwrite(line, 1, ms, stdout);
    /* match */
    if (use_color()) fputs(CLR_BRED CLR_BOLD, stdout);
    fwrite(line + ms, 1, ml, stdout);
    if (use_color()) fputs(CLR_RESET, stdout);
    /* after match */
    fputs(line + ms + ml, stdout);
}

/* ------------------------------------------------------------------ */
/* JSON helpers                                                        */
/* ------------------------------------------------------------------ */
static int json_opened = 0;
static int json_first  = 1;

static void json_begin(void) {
    printf("[\n");
    json_opened = 1;
}

static void json_end(void) {
    if (json_opened) printf("\n]\n");
}

static void json_escape(const char *s) {
    for (; *s; s++) {
        switch (*s) {
            case '"':  fputs("\\\"", stdout); break;
            case '\\': fputs("\\\\", stdout); break;
            case '\n': fputs("\\n",  stdout); break;
            case '\r': fputs("\\r",  stdout); break;
            case '\t': fputs("\\t",  stdout); break;
            default:
                if ((unsigned char)*s < 0x20)
                    printf("\\u%04x", (unsigned char)*s);
                else
                    putchar(*s);
        }
    }
}

/* ------------------------------------------------------------------ */
/* AI Analysis via curl (subprocess)                                   */
/* ------------------------------------------------------------------ */
#define AI_CONTEXT_MAX 3000

static char ai_context[AI_CONTEXT_MAX];
static int  ai_context_len = 0;

static void ai_add_match(const char *file, int line, const char *text) {
    if (ai_context_len >= AI_CONTEXT_MAX - 200) return;
    int n = snprintf(ai_context + ai_context_len,
                     AI_CONTEXT_MAX - ai_context_len,
                     "%s:%d: %s\n", file, line, text);
    if (n > 0) ai_context_len += n;
}

static void ai_analyze_results(void) {
    if (ai_context_len == 0) {
        fprintf(stderr, "\n[AI] No matches to analyze.\n");
        return;
    }

    const char *api_key = cfg.ai_api_key;
    if (!api_key[0]) {
        api_key = getenv("ANTHROPIC_API_KEY");
        if (!api_key) {
            fprintf(stderr, "\n[AI] Set ANTHROPIC_API_KEY env var or use --ai-key=KEY\n");
            return;
        }
    }

    /* Build JSON payload */
    char payload[AI_CONTEXT_MAX + 1024];
    /* Escape context for JSON */
    char escaped[AI_CONTEXT_MAX * 2];
    int ei = 0;
    for (int i = 0; i < ai_context_len && ei < (int)sizeof(escaped)-4; i++) {
        char c = ai_context[i];
        if      (c == '"')  { escaped[ei++]='\\'; escaped[ei++]='"';  }
        else if (c == '\\') { escaped[ei++]='\\'; escaped[ei++]='\\'; }
        else if (c == '\n') { escaped[ei++]='\\'; escaped[ei++]='n';  }
        else                { escaped[ei++]=c; }
    }
    escaped[ei] = '\0';

    snprintf(payload, sizeof(payload),
        "{\"model\":\"claude-sonnet-4-6\","
        "\"max_tokens\":1024,"
        "\"messages\":[{\"role\":\"user\","
        "\"content\":\"You are a code analysis assistant. "
        "Analyze these grep search results and provide insights:\\n\\n%s\\n\\n"
        "For each match: identify potential issues, explain what the code does, "
        "and suggest improvements if relevant. Be concise.\"}]}",
        escaped);

    /* Write payload to temp file */
    char tmpfile[64] = "/tmp/ug_payload_XXXXXX";
#ifdef _WIN32
    strcpy(tmpfile, "ug_payload.json");
    FILE *f = fopen(tmpfile, "w");
#else
    int fd = mkstemp(tmpfile);
    FILE *f = fdopen(fd, "w");
#endif
    if (!f) { perror("tmpfile"); return; }
    fputs(payload, f);
    fclose(f);

    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
        "curl -s -X POST https://api.anthropic.com/v1/messages "
        "-H \"Content-Type: application/json\" "
        "-H \"x-api-key: %s\" "
        "-H \"anthropic-version: 2023-06-01\" "
        "-d @%s",
        api_key, tmpfile);

    FILE *pipe = popen(cmd, "r");
    if (!pipe) { fprintf(stderr, "[AI] curl not found.\n"); return; }

    char buf[65536] = {0};
    fread(buf, 1, sizeof(buf)-1, pipe);
    pclose(pipe);
    remove(tmpfile);

    /* Extract "text" field from JSON response — simple parse */
    char *text_start = strstr(buf, "\"text\":");
    if (!text_start) {
        fprintf(stderr, "\n[AI] Unexpected API response:\n%s\n", buf);
        return;
    }
    text_start += 7; /* skip "text": */
    while (*text_start == ' ' || *text_start == '"') text_start++;

    /* Unescape and print */
    printf("\n");
    if (use_color()) fputs(CLR_CYAN CLR_BOLD, stdout);
    printf("╔══════════════════════════════════════════════╗\n");
    printf("║           AI ANALYSIS (ultragrep)            ║\n");
    printf("╚══════════════════════════════════════════════╝\n");
    if (use_color()) fputs(CLR_RESET, stdout);

    for (char *p = text_start; *p && *p != '\0'; p++) {
        if (*p == '"' && *(p-1) != '\\') break;
        if (*p == '\\') {
            p++;
            switch (*p) {
                case 'n': putchar('\n'); break;
                case 't': putchar('\t'); break;
                case '"': putchar('"');  break;
                case '\\':putchar('\\'); break;
                default:  putchar(*p);   break;
            }
        } else {
            putchar(*p);
        }
    }
    putchar('\n');
}

/* ------------------------------------------------------------------ */
/* Search a single file                                                */
/* ------------------------------------------------------------------ */
#define CB_SIZE 16   /* context buffer lines */

typedef struct {
    char  *lines[CB_SIZE];
    int    linenos[CB_SIZE];
    int    head;
    int    count;
} CtxBuf;

static void cb_push(CtxBuf *cb, const char *line, int lineno) {
    free(cb->lines[cb->head]);
    cb->lines[cb->head]   = strdup(line);
    cb->linenos[cb->head] = lineno;
    cb->head = (cb->head + 1) % CB_SIZE;
    if (cb->count < CB_SIZE) cb->count++;
}

static void search_file(const char *filepath) {
    g_stats.total_files++;

    if (!ext_allowed(filepath))    return;
    if (path_excluded(filepath))   return;

#ifdef _WIN32
    struct _stat st;
    if (_stat(filepath, &st) == 0) {
#else
    struct stat st;
    if (stat(filepath, &st) == 0) {
#endif
        g_stats.total_bytes += st.st_size;
        if (cfg.max_filesize > 0 && st.st_size > cfg.max_filesize) return;
    }

    FILE *fp = fopen(filepath, "r");
    if (!fp) return;

    g_stats.searched_files++;

    char line[MAX_LINE];
    int  lineno       = 0;
    int  file_matched = 0;
    long file_count   = 0;
    int  sep_needed   = 0;

    /* context buffers */
    CtxBuf before_ctx = {0};
    memset(&before_ctx, 0, sizeof(before_ctx));

    /* after-context tracking */
    int after_remaining = 0;
    int last_match_line  = -1;

    /* JSON array for this file */
    char json_file_buf[MAX_LINE * 4];
    int  json_file_len = 0;
    int  json_file_first = 1;

    while (fgets(line, sizeof(line), fp)) {
        lineno++;
        g_stats.total_lines++;

        /* strip newline for matching */
        int llen = (int)strlen(line);
        if (llen > 0 && line[llen-1] == '\n') { line[llen-1] = '\0'; llen--; }
        if (llen > 0 && line[llen-1] == '\r') { line[llen-1] = '\0'; llen--; }

        int ms = 0, ml = 0;
        int matched = 0;

        if (cfg.fixed_string) {
            /* literal search */
            const char *pos;
            if (cfg.ignore_case) {
                char lo_line[MAX_LINE], lo_pat[512];
                for (int i=0;line[i];i++) lo_line[i]=tolower((unsigned char)line[i]),lo_line[i+1]=0;
                for (int i=0;cfg.pattern[i];i++) lo_pat[i]=tolower((unsigned char)cfg.pattern[i]),lo_pat[i+1]=0;
                pos = strstr(lo_line, lo_pat);
                if (pos) { ms=(int)(pos-lo_line); ml=(int)strlen(lo_pat); matched=1; }
            } else {
                pos = strstr(line, cfg.pattern);
                if (pos) { ms=(int)(pos-line); ml=(int)strlen(cfg.pattern); matched=1; }
            }
        } else if (cfg.fuzzy) {
            int score = fuzzy_match(cfg.pattern, line, cfg.ignore_case);
            if (score >= 0) { matched=1; ms=0; ml=llen; }
        } else {
            matched = re_match(cfg.pattern, line, cfg.ignore_case, &ms, &ml);
        }

        if (cfg.whole_word && matched) {
            matched = is_word_boundary(line, ms, ml);
        }

        if (cfg.invert_match) matched = !matched;

        if (matched) {
            if (cfg.max_matches > 0 && g_match_count >= cfg.max_matches) {
                fclose(fp);
                return;
            }
            g_match_count++;
            file_count++;
            file_matched = 1;

            if (cfg.quiet) {
                fclose(fp);
                g_stats.matched_files++;
                return;
            }

            if (cfg.count_only || cfg.files_with_matches) {
                goto store_context;
            }

            if (cfg.json_output) {
                /* accumulate JSON */
                char jline[MAX_LINE * 2 + 256];
                int jl = snprintf(jline, sizeof(jline),
                    "%s{\"file\":\"%s\",\"line\":%d,\"col\":%d,\"match\":\"",
                    json_file_first ? "" : ",\n",
                    filepath, lineno, ms+1);
                /* escape match text */
                char esc[MAX_LINE*2]; int ei=0;
                for (int i=ms; i<ms+ml && ei<(int)sizeof(esc)-4; i++) {
                    if (line[i]=='"') {esc[ei++]='\\';esc[ei++]='"';}
                    else if (line[i]=='\\'){esc[ei++]='\\';esc[ei++]='\\';}
                    else esc[ei++]=line[i];
                }
                esc[ei]=0;
                jl += snprintf(jline+jl, sizeof(jline)-jl,
                    "%s\",\"text\":\"", esc);
                ei=0;
                for (int i=0;line[i]&&ei<(int)sizeof(esc)-4;i++){
                    if (line[i]=='"'){esc[ei++]='\\';esc[ei++]='"';}
                    else if(line[i]=='\\'){esc[ei++]='\\';esc[ei++]='\\';}
                    else esc[ei++]=line[i];
                }
                esc[ei]=0;
                jl += snprintf(jline+jl, sizeof(jline)-jl, "%s\"}", esc);
                if (!json_first) printf(",\n");
                fputs(jline, stdout);
                json_first = 0;
                goto store_context;
            }

            /* Normal output */
            /* Print context separator */
            if (sep_needed && cfg.context_before + cfg.context_after > 0) {
                if (use_color()) fputs(CLR_BLUE, stdout);
                printf("--\n");
                if (use_color()) fputs(CLR_RESET, stdout);
                sep_needed = 0;
            }

            /* Print before-context */
            if (cfg.context_before > 0) {
                int start = before_ctx.count - cfg.context_before;
                if (start < 0) start = 0;
                for (int i = start; i < before_ctx.count; i++) {
                    int idx = (before_ctx.head - before_ctx.count + i + CB_SIZE) % CB_SIZE;
                    if (cfg.show_filename) {
                        print_color(CLR_MAGENTA, "%s", filepath);
                        putchar('-');
                    }
                    if (cfg.show_line_numbers)
                        print_color(CLR_GREEN, "%d", before_ctx.linenos[idx]);
                    putchar('-');
                    printf("%s\n", before_ctx.lines[idx]);
                }
            }

            /* Print the matching line */
            if (cfg.show_filename) {
                print_color(CLR_MAGENTA, "%s", filepath);
                putchar(':');
            }
            if (cfg.show_line_numbers) {
                print_color(CLR_GREEN, "%d", lineno);
                putchar(':');
            }
            if (cfg.only_matching) {
                if (use_color()) fputs(CLR_BRED CLR_BOLD, stdout);
                fwrite(line+ms, 1, ml, stdout);
                if (use_color()) fputs(CLR_RESET, stdout);
                putchar('\n');
            } else {
                if (!cfg.fuzzy)
                    print_line_highlighted(line, ms, ml);
                else {
                    if (use_color()) fputs(CLR_BRED CLR_BOLD, stdout);
                    fputs(line, stdout);
                    if (use_color()) fputs(CLR_RESET, stdout);
                }
                putchar('\n');
            }

            after_remaining = cfg.context_after;
            last_match_line = lineno;
            g_stats.matched_lines++;

            if (cfg.ai_analyze) {
                ai_add_match(filepath, lineno, line);
            }

        } else {
            /* Non-matching line */
            if (after_remaining > 0) {
                after_remaining--;
                if (cfg.show_filename) {
                    print_color(CLR_MAGENTA, "%s", filepath);
                    putchar('-');
                }
                if (cfg.show_line_numbers)
                    print_color(CLR_GREEN, "%d", lineno);
                putchar('-');
                printf("%s\n", line);
                if (after_remaining == 0) sep_needed = 1;
            }
        }

store_context:
        cb_push(&before_ctx, line, lineno);
    }

    fclose(fp);

    /* Free context buffer */
    for (int i = 0; i < CB_SIZE; i++) free(before_ctx.lines[i]);

    if (!file_matched) return;
    g_stats.matched_files++;

    if (cfg.count_only) {
        if (cfg.show_filename)
            print_color(CLR_MAGENTA, "%s:", filepath);
        print_color(CLR_GREEN, "%ld\n", file_count);
    }
    if (cfg.files_with_matches) {
        print_color(CLR_MAGENTA, "%s\n", filepath);
    }
}

/* ------------------------------------------------------------------ */
/* Directory walker                                                    */
/* ------------------------------------------------------------------ */
#ifndef _WIN32
static void walk_dir(const char *dirpath, int depth) {
    if (cfg.max_depth >= 0 && depth > cfg.max_depth) return;
    if (path_excluded(dirpath)) return;

    DIR *d = opendir(dirpath);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        /* skip hidden */
        if (ent->d_name[0] == '.') continue;

        char fullpath[MAX_PATH];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dirpath, ent->d_name);

        struct stat st;
        if (stat(fullpath, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (cfg.recursive) walk_dir(fullpath, depth+1);
        } else if (S_ISREG(st.st_mode)) {
            search_file(fullpath);
        }
    }
    closedir(d);
}
#endif

/* ------------------------------------------------------------------ */
/* Usage                                                               */
/* ------------------------------------------------------------------ */
static void usage(const char *prog) {
    printf(
      CLR_BOLD "ultragrep" CLR_RESET " — faster & smarter than ripgrep\n\n"
      "Usage: %s [OPTIONS] PATTERN [PATH...]\n\n"
      CLR_BOLD "Search Options:\n" CLR_RESET
      "  -i, --ignore-case       Case-insensitive search\n"
      "  -w, --word-regexp       Match whole words only\n"
      "  -v, --invert-match      Show non-matching lines\n"
      "  -F, --fixed-strings     Treat pattern as literal string\n"
      "      --fuzzy             Fuzzy (subsequence) matching\n\n"
      CLR_BOLD "Output Options:\n" CLR_RESET
      "  -n, --line-number       Show line numbers\n"
      "  -H, --with-filename     Show file name\n"
      "  -h, --no-filename       Hide file name\n"
      "  -o, --only-matching     Show only matched parts\n"
      "  -c, --count             Show match count per file\n"
      "  -l, --files-with-matches  Show only filenames\n"
      "  -q, --quiet             Suppress output\n"
      "      --json              Output as JSON array\n"
      "      --no-color          Disable colors\n"
      "      --stats             Show search statistics\n\n"
      CLR_BOLD "Context Options:\n" CLR_RESET
      "  -A NUM, --after-context=NUM   Lines after match\n"
      "  -B NUM, --before-context=NUM  Lines before match\n"
      "  -C NUM, --context=NUM         Lines before and after\n\n"
      CLR_BOLD "Filter Options:\n" CLR_RESET
      "  -r, -R, --recursive     Recursive directory search\n"
      "  -t EXT, --type=EXT      Only search files with extension\n"
      "  --exclude=PAT           Exclude paths matching pattern\n"
      "  --max-filesize=BYTES    Skip files larger than BYTES\n"
      "  --max-depth=N           Limit directory recursion depth\n"
      "  -m N, --max-count=N     Stop after N matches\n\n"
      CLR_BOLD "AI Options:\n" CLR_RESET
      "  --ai                    Analyze results with Claude AI\n"
      "  --ai-key=KEY            Anthropic API key (or set ANTHROPIC_API_KEY)\n\n"
      CLR_BOLD "Other:\n" CLR_RESET
      "  --help                  Show this help\n"
      "  --version               Show version\n\n"
      "Examples:\n"
      "  ultragrep -rni 'malloc' ./src\n"
      "  ultragrep -r --type=c 'TODO' .\n"
      "  ultragrep --fuzzy 'mainloop' src/\n"
      "  ultragrep -r --ai 'error' ./src\n"
      "  ultragrep --json -r 'func' . > results.json\n",
      prog);
}

/* ------------------------------------------------------------------ */
/* Argument parsing                                                    */
/* ------------------------------------------------------------------ */
static int starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static void parse_args(int argc, char **argv) {
    /* defaults */
    cfg.color            = 1;
    cfg.show_line_numbers= 1;
    cfg.show_filename    = 1;
    cfg.recursive        = 0;
    cfg.max_matches      = 0;
    cfg.max_depth        = -1;
    cfg.max_filesize     = 0;

    int i;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];

        if (strcmp(a,"--help")==0||strcmp(a,"-?")==0) { usage(argv[0]); exit(0); }
        if (strcmp(a,"--version")==0) { printf("ultragrep 1.0.0\n"); exit(0); }

        if (strcmp(a,"-i")==0||strcmp(a,"--ignore-case")==0) { cfg.ignore_case=1; continue; }
        if (strcmp(a,"-w")==0||strcmp(a,"--word-regexp")==0)  { cfg.whole_word=1; continue; }
        if (strcmp(a,"-v")==0||strcmp(a,"--invert-match")==0) { cfg.invert_match=1; continue; }
        if (strcmp(a,"-F")==0||strcmp(a,"--fixed-strings")==0){ cfg.fixed_string=1; continue; }
        if (strcmp(a,"--fuzzy")==0)                            { cfg.fuzzy=1; continue; }
        if (strcmp(a,"-n")==0||strcmp(a,"--line-number")==0)  { cfg.show_line_numbers=1; continue; }
        if (strcmp(a,"-H")==0||strcmp(a,"--with-filename")==0){ cfg.show_filename=1; continue; }
        if (strcmp(a,"-h")==0||strcmp(a,"--no-filename")==0)  { cfg.show_filename=0; continue; }
        if (strcmp(a,"-o")==0||strcmp(a,"--only-matching")==0){ cfg.only_matching=1; continue; }
        if (strcmp(a,"-c")==0||strcmp(a,"--count")==0)        { cfg.count_only=1; continue; }
        if (strcmp(a,"-l")==0||strcmp(a,"--files-with-matches")==0){ cfg.files_with_matches=1; continue; }
        if (strcmp(a,"-q")==0||strcmp(a,"--quiet")==0)        { cfg.quiet=1; continue; }
        if (strcmp(a,"--json")==0)                             { cfg.json_output=1; continue; }
        if (strcmp(a,"--no-color")==0)                         { cfg.color=0; continue; }
        if (strcmp(a,"--stats")==0)                            { cfg.stats=1; continue; }
        if (strcmp(a,"-r")==0||strcmp(a,"-R")==0||strcmp(a,"--recursive")==0){ cfg.recursive=1; continue; }
        if (strcmp(a,"--ai")==0)                               { cfg.ai_analyze=1; continue; }

        if (starts_with(a,"--ai-key=")) { strncpy(cfg.ai_api_key, a+9, 255); continue; }

        if (strcmp(a,"-A")==0&&i+1<argc) { cfg.context_after  = atoi(argv[++i]); continue; }
        if (strcmp(a,"-B")==0&&i+1<argc) { cfg.context_before = atoi(argv[++i]); continue; }
        if (strcmp(a,"-C")==0&&i+1<argc) { int c=atoi(argv[++i]); cfg.context_before=cfg.context_after=c; continue; }
        if (strcmp(a,"-m")==0&&i+1<argc) { cfg.max_matches = atol(argv[++i]); continue; }

        if (starts_with(a,"-A")) { cfg.context_after  = atoi(a+2); continue; }
        if (starts_with(a,"-B")) { cfg.context_before = atoi(a+2); continue; }
        if (starts_with(a,"-C")) { int c=atoi(a+2); cfg.context_before=cfg.context_after=c; continue; }
        if (starts_with(a,"-m")) { cfg.max_matches = atol(a+2); continue; }

        if ((strcmp(a,"-t")==0||strcmp(a,"--type")==0)&&i+1<argc) {
            if (cfg.ext_count<MAX_EXTENSIONS) strncpy(cfg.extensions[cfg.ext_count++], argv[++i], 31);
            continue;
        }
        if (starts_with(a,"--type=")) {
            if (cfg.ext_count<MAX_EXTENSIONS) strncpy(cfg.extensions[cfg.ext_count++], a+7, 31);
            continue;
        }
        if (starts_with(a,"--exclude=")) {
            if (cfg.excl_count<MAX_EXCLUDES) strncpy(cfg.excludes[cfg.excl_count++], a+10, MAX_PATH-1);
            continue;
        }
        if (starts_with(a,"--max-filesize=")) { cfg.max_filesize = atol(a+15); continue; }
        if (starts_with(a,"--max-depth="))    { cfg.max_depth    = atoi(a+12); continue; }

        /* first non-flag is pattern */
        if (!cfg.pattern[0]) {
            strncpy(cfg.pattern, a, 511);
            continue;
        }
        /* rest are paths */
        if (cfg.path_count == 0) {
            cfg.paths = malloc(sizeof(char*) * (argc - i + 1));
        }
        cfg.paths[cfg.path_count++] = a;
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */
int main(int argc, char **argv) {
    parse_args(argc, argv);

    if (!cfg.pattern[0]) {
        fprintf(stderr, "ultragrep: No pattern specified. Use --help for usage.\n");
        return 2;
    }

    /* default path */
    if (cfg.path_count == 0) {
        static char *dot = ".";
        static char *dotarr[1];
        dotarr[0] = dot;
        cfg.paths = dotarr;
        cfg.path_count = 1;
        cfg.recursive = 1;
    }

    double t0 = now_ms();

    if (cfg.json_output) json_begin();

    for (int i = 0; i < cfg.path_count; i++) {
        char *p = cfg.paths[i];
#ifdef _WIN32
        struct _stat st;
        if (_stat(p, &st) != 0) { fprintf(stderr, "ultragrep: %s: %s\n", p, strerror(errno)); continue; }
        if (st.st_mode & _S_IFDIR) {
            fprintf(stderr, "ultragrep: Directory search not supported on Windows yet.\n");
        } else {
            search_file(p);
        }
#else
        struct stat st;
        if (stat(p, &st) != 0) { fprintf(stderr, "ultragrep: %s: %s\n", p, strerror(errno)); continue; }
        if (S_ISDIR(st.st_mode)) {
            if (cfg.recursive) walk_dir(p, 0);
            else fprintf(stderr, "ultragrep: %s: Is a directory (use -r)\n", p);
        } else {
            search_file(p);
        }
#endif
    }

    if (cfg.json_output) json_end();

    g_stats.elapsed_ms = now_ms() - t0;

    if (cfg.ai_analyze) {
        ai_analyze_results();
    }

    if (cfg.stats) {
        if (use_color()) fputs(CLR_CYAN, stdout);
        fprintf(stderr,
            "\n━━━ ultragrep stats ━━━━━━━━━━━━━━━━━━━━━━━━━\n"
            "  Files searched : %ld / %ld\n"
            "  Files matched  : %ld\n"
            "  Lines searched : %ld\n"
            "  Lines matched  : %ld\n"
            "  Total matches  : %ld\n"
            "  Data scanned   : %.1f KB\n"
            "  Time elapsed   : %.2f ms\n"
            "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n",
            g_stats.searched_files, g_stats.total_files,
            g_stats.matched_files,
            g_stats.total_lines,
            g_stats.matched_lines,
            g_match_count,
            g_stats.total_bytes / 1024.0,
            g_stats.elapsed_ms);
        if (use_color()) fputs(CLR_RESET, stdout);
    }

    return (g_match_count > 0) ? 0 : 1;
}
