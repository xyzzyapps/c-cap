/*
 * LLVM IR code generator for TCC / c cap
 *
 * Emits textual LLVM IR (.ll) instead of native machine code.
 *
 * The TinyCC generic code generator is a virtual-register machine.
 * Each virtual register is represented by an LLVM alloca, local frame
 * offsets are represented relative to a single %frame_base pointer and
 * branches are resolved through a position table built from TinyCC's
 * pseudo code offsets (the "ind" variable).
 */

#ifdef TARGET_DEFS_ONLY

/* number of available virtual registers */
#define NB_REGS         12
#define NB_ASM_REGS     0

/* register classes */
#define RC_INT          0x0001
#define RC_FLOAT        0x0002
#define RC_IRET         0x0004
#define RC_FRET         0x0008

#define REG_IRET        0
#define REG_FRET        6

/* pointer size, in bytes */
#define PTR_SIZE        8

/* long double size and alignment, in bytes */
#define LDOUBLE_SIZE    16
#define LDOUBLE_ALIGN   16
/* maximum alignment (for aligned attribute support) */
#define MAX_ALIGN       16

/* x86-64 ELF relocation constants used by generic compiler code */
#define EM_TCC_TARGET   EM_X86_64
#define R_DATA_32       R_X86_64_32S
#define R_DATA_PTR      R_X86_64_64
#define R_JMP_SLOT      R_X86_64_JUMP_SLOT
#define R_GLOB_DAT      R_X86_64_GLOB_DAT
#define R_COPY          R_X86_64_COPY
#define R_RELATIVE      R_X86_64_RELATIVE
#define R_NUM           R_X86_64_NUM
#define ELF_START_ADDR  0x400000
#define ELF_PAGE_SIZE   0x1000

#define TCC_TARGET_NATIVE_STRUCT_COPY
ST_FUNC void gen_struct_copy(int size);

#else /* ! TARGET_DEFS_ONLY */

#define USING_GLOBALS
#include "tcc.h"
#include <assert.h>
#include <stdarg.h>

ST_DATA const char * const target_machine_defs =
    "__x86_64__\0"
    "__x86_64\0"
    "__amd64__\0"
    "__LLVM__\0"
    ;

ST_DATA const int reg_classes[NB_REGS] = {
    RC_INT | RC_IRET,   /* 0: integer return */
    RC_INT,
    RC_INT,
    RC_INT,
    RC_INT,
    RC_INT,
    RC_FLOAT | RC_FRET, /* 6: float return */
    RC_FLOAT,
    RC_FLOAT,
    RC_FLOAT,
    RC_FLOAT,
    RC_FLOAT
};

/* ------------------------------------------------------------------------- */
/* small string helpers                                                      */

typedef struct LLStr {
    char *p;
    int len;
    int cap;
} LLStr;

static void ll_str_init(LLStr *s)
{
    s->p = NULL;
    s->len = 0;
    s->cap = 0;
}

static void ll_str_free(LLStr *s)
{
    tcc_free(s->p);
    s->p = NULL;
    s->len = 0;
    s->cap = 0;
}

static void ll_str_addn(LLStr *s, const char *txt, int n)
{
    if (s->len + n + 1 > s->cap) {
        int newcap = (s->len + n + 1) * 2 + 256;
        s->p = tcc_realloc(s->p, newcap);
        s->cap = newcap;
    }
    memcpy(s->p + s->len, txt, n);
    s->len += n;
    s->p[s->len] = '\0';
}

static void ll_str_add(LLStr *s, const char *txt)
{
    ll_str_addn(s, txt, (int)strlen(txt));
}

static void ll_str_addf(LLStr *s, const char *fmt, ...)
{
    char buf[1024];
    int n;
    va_list ap;

    va_start(ap, fmt);
#ifdef _MSC_VER
    n = _vsnprintf(buf, sizeof(buf), fmt, ap);
#else
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
#endif
    va_end(ap);
    if (n < 0) {
        /* fallback: format into a larger buffer */
        int sz = 4096;
        char *big = tcc_malloc(sz);
        va_start(ap, fmt);
#ifdef _MSC_VER
        n = _vsnprintf(big, sz, fmt, ap);
#else
        n = vsnprintf(big, sz, fmt, ap);
#endif
        va_end(ap);
        if (n < 0)
            n = sz - 1;
        ll_str_addn(s, big, n);
        tcc_free(big);
    } else if (n >= (int)sizeof(buf)) {
        char *big = tcc_malloc(n + 1);
        va_start(ap, fmt);
#ifdef _MSC_VER
        _vsnprintf(big, n + 1, fmt, ap);
#else
        vsnprintf(big, n + 1, fmt, ap);
#endif
        va_end(ap);
        ll_str_addn(s, big, n);
        tcc_free(big);
    } else {
        ll_str_addn(s, buf, n);
    }
}

static char *ll_xstrdup(const char *s)
{
    int n = (int)strlen(s) + 1;
    char *r = tcc_malloc(n);
    memcpy(r, s, n);
    return r;
}

static char *ll_xfmt(const char *fmt, ...)
{
    LLStr s;
    va_list ap;
    char buf[1024];
    int n;

    ll_str_init(&s);
    va_start(ap, fmt);
#ifdef _MSC_VER
    n = _vsnprintf(buf, sizeof(buf), fmt, ap);
#else
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
#endif
    va_end(ap);
    if (n < 0) {
        n = (int)strlen(buf);
    }
    if (n < (int)sizeof(buf)) {
        ll_str_addn(&s, buf, n);
    } else {
        char *big = tcc_malloc(n + 1);
        va_start(ap, fmt);
#ifdef _MSC_VER
        _vsnprintf(big, n + 1, fmt, ap);
#else
        vsnprintf(big, n + 1, fmt, ap);
#endif
        va_end(ap);
        ll_str_addn(&s, big, n);
        tcc_free(big);
    }
    return s.p;
}

/* ------------------------------------------------------------------------- */
/* LLVM identifier helpers                                                   */

static int ll_ident_char(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '$';
}

static char *ll_global_ref(const char *name)
{
    LLStr s;
    int i;
    int plain = name[0] != '\0' && !(name[0] >= '0' && name[0] <= '9');
    for (i = 0; name[i]; i++) {
        if (!ll_ident_char((unsigned char)name[i])) {
            plain = 0;
            break;
        }
    }
    ll_str_init(&s);
    if (plain) {
        ll_str_addf(&s, "@%s", name);
    } else {
        ll_str_add(&s, "@\"");
        for (i = 0; name[i]; i++) {
            unsigned char c = (unsigned char)name[i];
            if (ll_ident_char(c))
                ll_str_addf(&s, "%c", c);
            else
                ll_str_addf(&s, "\\%02X", c);
        }
        ll_str_add(&s, "\"");
    }
    return s.p;
}

static char *ll_section_global(int sh_num)
{
    return ll_xfmt("@__ccap_s%d", sh_num);
}

/* ------------------------------------------------------------------------- */
/* module accumulation state                                                 */

typedef struct LLFuncOut {
    char *name;
    char *text;
} LLFuncOut;

typedef struct LLExternDecl {
    char *name;
    char *ret;
    char *params;   /* comma separated llvm types (without names), may include "..." */
} LLExternDecl;

static TCCState *ll_mod_state;

static LLFuncOut *ll_mod_funcs;
static int ll_mod_nfuncs, ll_mod_capfuncs;

static char **ll_mod_extern_globals;
static int ll_mod_nextern_globals, ll_mod_capextern_globals;

static char **ll_mod_extern_tls;
static int ll_mod_nextern_tls, ll_mod_capextern_tls;

static char **ll_mod_extern_funcnames; /* address-taken functions without decl */
static int ll_mod_nextern_funcnames, ll_mod_capextern_funcnames;

static LLExternDecl *ll_mod_decls;
static int ll_mod_ndecls, ll_mod_capdecls;

static int ll_mod_used_memcpy;
static int ll_mod_used_va_start;
static int ll_mod_used_tls;

static LLStr ll_dbg_nodes;
static int ll_dbg_next_id;
static int ll_dbg_enabled;
static int ll_dbg_cu_id;
static int ll_dbg_types_id;
static int ll_dbg_srctype_id;
static int ll_dbg_flag_ver_id;
static int ll_dbg_flag_wchar_id;
static int ll_dbg_cur_file_id;
static int ll_dbg_cur_line;
static char **ll_dbg_files;
static int *ll_dbg_file_ids;
static int ll_dbg_nfiles;
static int ll_dbg_capfiles;

static void ll_module_reset(TCCState *s1)
{
    int i;
    for (i = 0; i < ll_mod_nfuncs; i++) {
        tcc_free(ll_mod_funcs[i].name);
        tcc_free(ll_mod_funcs[i].text);
    }
    ll_mod_nfuncs = 0;
    for (i = 0; i < ll_mod_nextern_globals; i++)
        tcc_free(ll_mod_extern_globals[i]);
    ll_mod_nextern_globals = 0;
    for (i = 0; i < ll_mod_nextern_tls; i++)
        tcc_free(ll_mod_extern_tls[i]);
    ll_mod_nextern_tls = 0;
    for (i = 0; i < ll_mod_nextern_funcnames; i++)
        tcc_free(ll_mod_extern_funcnames[i]);
    ll_mod_nextern_funcnames = 0;
    for (i = 0; i < ll_mod_ndecls; i++) {
        tcc_free(ll_mod_decls[i].name);
        tcc_free(ll_mod_decls[i].ret);
        tcc_free(ll_mod_decls[i].params);
    }
    ll_mod_ndecls = 0;
    ll_mod_used_memcpy = 0;
    ll_mod_used_va_start = 0;
    ll_mod_used_tls = 0;
    ll_str_free(&ll_dbg_nodes);
    ll_str_init(&ll_dbg_nodes);
    ll_dbg_next_id = 1;
    ll_dbg_enabled = 0;
    ll_dbg_cu_id = 0;
    ll_dbg_types_id = 0;
    ll_dbg_srctype_id = 0;
    ll_dbg_flag_ver_id = 0;
    ll_dbg_flag_wchar_id = 0;
    ll_dbg_cur_file_id = 0;
    ll_dbg_cur_line = 0;
    for (i = 0; i < ll_dbg_nfiles; i++)
        tcc_free(ll_dbg_files[i]);
    ll_dbg_nfiles = 0;
    ll_mod_state = s1;
}

static void ll_module_ensure(TCCState *s1)
{
    if (ll_mod_state != s1)
        ll_module_reset(s1);
}

static void ll_add_func_out(const char *name, const char *text)
{
    if (ll_mod_nfuncs >= ll_mod_capfuncs) {
        ll_mod_capfuncs = ll_mod_capfuncs * 2 + 16;
        ll_mod_funcs = tcc_realloc(ll_mod_funcs,
                                   ll_mod_capfuncs * sizeof(LLFuncOut));
    }
    ll_mod_funcs[ll_mod_nfuncs].name = ll_xstrdup(name);
    ll_mod_funcs[ll_mod_nfuncs].text = ll_xstrdup(text);
    ll_mod_nfuncs++;
}

static void ll_note_extern_global(const char *name)
{
    int i;
    for (i = 0; i < ll_mod_nextern_globals; i++)
        if (!strcmp(ll_mod_extern_globals[i], name))
            return;
    if (ll_mod_nextern_globals >= ll_mod_capextern_globals) {
        ll_mod_capextern_globals = ll_mod_capextern_globals * 2 + 16;
        ll_mod_extern_globals = tcc_realloc(ll_mod_extern_globals,
                                   ll_mod_capextern_globals * sizeof(char *));
    }
    ll_mod_extern_globals[ll_mod_nextern_globals++] = ll_xstrdup(name);
}

static void ll_note_extern_tls(const char *name)
{
    int i;
    for (i = 0; i < ll_mod_nextern_tls; i++)
        if (!strcmp(ll_mod_extern_tls[i], name))
            return;
    if (ll_mod_nextern_tls >= ll_mod_capextern_tls) {
        ll_mod_capextern_tls = ll_mod_capextern_tls * 2 + 16;
        ll_mod_extern_tls = tcc_realloc(ll_mod_extern_tls,
                                   ll_mod_capextern_tls * sizeof(char *));
    }
    ll_mod_extern_tls[ll_mod_nextern_tls++] = ll_xstrdup(name);
}

static void ll_note_extern_funcname(const char *name)
{
    int i;
    for (i = 0; i < ll_mod_nextern_funcnames; i++)
        if (!strcmp(ll_mod_extern_funcnames[i], name))
            return;
    if (ll_mod_nextern_funcnames >= ll_mod_capextern_funcnames) {
        ll_mod_capextern_funcnames = ll_mod_capextern_funcnames * 2 + 16;
        ll_mod_extern_funcnames = tcc_realloc(ll_mod_extern_funcnames,
                                   ll_mod_capextern_funcnames * sizeof(char *));
    }
    ll_mod_extern_funcnames[ll_mod_nextern_funcnames++] = ll_xstrdup(name);
}

static void ll_note_extern_decl(const char *name, const char *ret,
                                const char *params)
{
    int i;
    for (i = 0; i < ll_mod_ndecls; i++) {
        if (!strcmp(ll_mod_decls[i].name, name))
            return;
    }
    if (ll_mod_ndecls >= ll_mod_capdecls) {
        ll_mod_capdecls = ll_mod_capdecls * 2 + 16;
        ll_mod_decls = tcc_realloc(ll_mod_decls,
                                   ll_mod_capdecls * sizeof(LLExternDecl));
    }
    ll_mod_decls[ll_mod_ndecls].name = ll_xstrdup(name);
    ll_mod_decls[ll_mod_ndecls].ret = ll_xstrdup(ret);
    ll_mod_decls[ll_mod_ndecls].params = ll_xstrdup(params);
    ll_mod_ndecls++;
}

/* ------------------------------------------------------------------------- */
/* per-function IR builder                                                   */

typedef struct LLInst {
    char *text;   /* NULL for branch placeholder */
    int is_term;
    int br_id;    /* -1 or 0-based branch index */
} LLInst;

typedef struct LLBlock {
    LLInst *inst;
    int n, cap;
} LLBlock;

typedef struct LLBranch {
    int cond;
    char *cond_ssa;
    int chain_next;  /* 0 or branch id + 1 */
    char *target_label;
    int target_pos;  /* -1 if resolved */
    int block;
    int inst;
    int false_block;
} LLBranch;

typedef struct LLPos {
    int block;
    int index;
} LLPos;

typedef struct LLPosLabel {
    int pos;
    int block;
    int index;
    char *label;
} LLPosLabel;

static int ll_active;
static TCCState *ll_s1;
static Sym *ll_fn_sym;
static CType ll_fn_ret;
static int ll_fn_struct_ret;
static int ll_fn_small_ret_size;
static int ll_fn_internal;
static int ll_fn_variadic;
static int ll_fn_old;
static char *ll_fn_name;
static int ll_fn_dbg_id;
static int ll_fn_dbg_loc_line;
static int ll_fn_dbg_loc_id;

static int ll_base_ind;
static int ll_cur_block;
static LLBlock *ll_blocks;
static int ll_nblocks, ll_capblocks;
static LLBranch *ll_branches;
static int ll_nbranches, ll_capbranches;
static LLPos *ll_pos;
static int ll_npos, ll_cappos;
static LLPosLabel *ll_labels;
static int ll_nlabels, ll_caplabels;
static int ll_tmp_id;
static int ll_lbl_id;
static int ll_last_cmp_op;

static char *ll_newtmp(void)
{
    return ll_xfmt("%%t%d", ll_tmp_id++);
}

static char *ll_new_label(void)
{
    return ll_xfmt("L%d", ll_lbl_id++);
}

static int ll_add_block(void)
{
    int b;
    if (ll_nblocks >= ll_capblocks) {
        ll_capblocks = ll_capblocks * 2 + 16;
        ll_blocks = tcc_realloc(ll_blocks, ll_capblocks * sizeof(LLBlock));
    }
    b = ll_nblocks++;
    memset(&ll_blocks[b], 0, sizeof(LLBlock));
    return b;
}

static char *ll_block_label(int b)
{
    return ll_xfmt("bb%d", b);
}

static void ll_pos_push(int block, int index)
{
    if (ll_npos >= ll_cappos) {
        ll_cappos = ll_cappos * 2 + 128;
        ll_pos = tcc_realloc(ll_pos, ll_cappos * sizeof(LLPos));
    }
    ll_pos[ll_npos].block = block;
    ll_pos[ll_npos].index = index;
    ll_npos++;
}

static void ll_append_inst_raw(LLBlock *blk, char *text, int is_term, int br_id)
{
    if (blk->n >= blk->cap) {
        blk->cap = blk->cap * 2 + 16;
        blk->inst = tcc_realloc(blk->inst, blk->cap * sizeof(LLInst));
    }
    blk->inst[blk->n].text = text;
    blk->inst[blk->n].is_term = is_term;
    blk->inst[blk->n].br_id = br_id;
    blk->n++;
}

/* allocate the next metadata node id */
static int ll_dbg_new_id(void)
{
    return ll_dbg_next_id++;
}

/* append a metadata string with LLVM IR escaping */
static void ll_dbg_escape_str(LLStr *s, const char *str)
{
    int i;
    for (i = 0; str && str[i]; i++) {
        unsigned char c = (unsigned char)str[i];
        if (c == '"' || c == '\\' || c < 32 || c > 126)
            ll_str_addf(s, "\\%02X", c);
        else
            ll_str_addn(s, (const char *)&c, 1);
    }
}

/* return (or create) the DIFile node id for a source filename */
static int ll_dbg_get_file(const char *filename)
{
    int i, id;
    LLStr esc;
    if (!filename || !filename[0])
        filename = "<unknown>";
    for (i = 0; i < ll_dbg_nfiles; i++)
        if (!strcmp(ll_dbg_files[i], filename))
            return ll_dbg_file_ids[i];
    if (ll_dbg_nfiles >= ll_dbg_capfiles) {
        ll_dbg_capfiles = ll_dbg_capfiles * 2 + 8;
        ll_dbg_files = tcc_realloc(ll_dbg_files,
                                   ll_dbg_capfiles * sizeof(char *));
        ll_dbg_file_ids = tcc_realloc(ll_dbg_file_ids,
                                      ll_dbg_capfiles * sizeof(int));
    }
    id = ll_dbg_new_id();
    ll_dbg_files[ll_dbg_nfiles] = ll_xstrdup(filename);
    ll_dbg_file_ids[ll_dbg_nfiles] = id;
    ll_dbg_nfiles++;
    ll_str_init(&esc);
    ll_dbg_escape_str(&esc, filename);
    ll_str_addf(&ll_dbg_nodes,
                "!%d = !DIFile(filename: \"%s\", directory: \".\")\n",
                id, esc.p ? esc.p : "");
    ll_str_free(&esc);
    return id;
}

/* create the compile unit, module flags, and minimal subroutine type */
static void ll_dbg_ensure_cu(int file_id)
{
    if (ll_dbg_cu_id)
        return;
    if (!file_id)
        file_id = ll_dbg_get_file("<unknown>");
    ll_dbg_cu_id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes,
                "!%d = distinct !DICompileUnit(language: DW_LANG_C99, file: !%d, producer: \"ccap LLVM IR target\", isOptimized: false, runtimeVersion: 0, emissionKind: FullDebug)\n",
                ll_dbg_cu_id, file_id);
    ll_dbg_flag_ver_id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes,
                "!%d = !{i32 2, !\"Debug Info Version\", i32 3}\n",
                ll_dbg_flag_ver_id);
    ll_dbg_flag_wchar_id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes,
                "!%d = !{i32 1, !\"wchar_size\", i32 2}\n",
                ll_dbg_flag_wchar_id);
    ll_dbg_types_id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes, "!%d = !{null}\n", ll_dbg_types_id);
    ll_dbg_srctype_id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes,
                "!%d = !DISubroutineType(types: !%d)\n",
                ll_dbg_srctype_id, ll_dbg_types_id);
}

/* create a DISubprogram node for the function currently being emitted */
static void ll_dbg_ensure_fn(void)
{
    int file_id, line;
    LLStr esc;
    if (!ll_dbg_cur_file_id)
        ll_dbg_cur_file_id = ll_dbg_get_file("<unknown>");
    file_id = ll_dbg_cur_file_id;
    ll_dbg_ensure_cu(file_id);
    line = ll_dbg_cur_line > 0 ? ll_dbg_cur_line : 1;
    ll_fn_dbg_id = ll_dbg_new_id();
    ll_str_init(&esc);
    ll_dbg_escape_str(&esc, ll_fn_name ? ll_fn_name : "?");
    ll_str_addf(&ll_dbg_nodes,
                "!%d = distinct !DISubprogram(name: \"%s\", scope: !%d, file: !%d, line: %d, type: !%d, scopeLine: %d, spFlags: DISPFlagDefinition, unit: !%d)\n",
                ll_fn_dbg_id, esc.p ? esc.p : "", file_id, file_id,
                line, ll_dbg_srctype_id, line, ll_dbg_cu_id);
    ll_str_free(&esc);
    ll_fn_dbg_loc_line = -1;
    ll_fn_dbg_loc_id = 0;
}

/* return (or create) a DILocation node for the current source line */
static int ll_dbg_get_loc(void)
{
    int id;
    if (!ll_dbg_enabled || !ll_fn_dbg_id || ll_dbg_cur_line <= 0)
        return 0;
    if (ll_fn_dbg_loc_line == ll_dbg_cur_line && ll_fn_dbg_loc_id)
        return ll_fn_dbg_loc_id;
    id = ll_dbg_new_id();
    ll_str_addf(&ll_dbg_nodes,
                "!%d = !DILocation(line: %d, column: 0, scope: !%d)\n",
                id, ll_dbg_cur_line, ll_fn_dbg_id);
    ll_fn_dbg_loc_line = ll_dbg_cur_line;
    ll_fn_dbg_loc_id = id;
    return id;
}

/* frontend hook: record the current source file and line for DI metadata */
ST_FUNC void llvm_debug_line(TCCState *s1, const char *filename, int line)
{
    ll_module_ensure(s1);
    ll_dbg_enabled = 1;
    ll_dbg_cur_file_id = ll_dbg_get_file(filename);
    ll_dbg_cur_line = line;
    if (ll_active)
        ll_fn_dbg_loc_line = -1;
}

/* append an instruction, advancing ind and recording positions */
static void ll_emit_str(const char *text, int is_term)
{
    LLBlock *blk;
    char *saved = NULL;

    if (nocode_wanted)
        return;
    if (ll_dbg_enabled && ll_active && ll_fn_dbg_id) {
        int loc = ll_dbg_get_loc();
        if (loc) {
            LLStr d;
            ll_str_init(&d);
            ll_str_add(&d, text);
            ll_str_addf(&d, ", !dbg !%d", loc);
            saved = d.p;
        }
    }
    if (ll_cur_block < 0)
        ll_cur_block = ll_add_block();
    blk = &ll_blocks[ll_cur_block];
    ll_append_inst_raw(blk, saved ? saved : ll_xstrdup(text), is_term, -1);
    ind++;
    if (is_term) {
        int nb = ll_add_block();
        ll_cur_block = nb;
        ll_pos_push(nb, 0);
    } else {
        ll_pos_push(ll_cur_block, blk->n);
    }
}

static void ll_emitf(const char *fmt, ...)
{
    LLStr s;
    va_list ap;
    char buf[1024];
    int n;

    if (nocode_wanted)
        return;
    ll_str_init(&s);
    va_start(ap, fmt);
#ifdef _MSC_VER
    n = _vsnprintf(buf, sizeof(buf), fmt, ap);
#else
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
#endif
    va_end(ap);
    if (n < 0)
        n = (int)strlen(buf);
    if (n < (int)sizeof(buf)) {
        ll_str_addn(&s, buf, n);
    } else {
        char *big = tcc_malloc(n + 1);
        va_start(ap, fmt);
#ifdef _MSC_VER
        _vsnprintf(big, n + 1, fmt, ap);
#else
        vsnprintf(big, n + 1, fmt, ap);
#endif
        va_end(ap);
        ll_str_addn(&s, big, n);
        tcc_free(big);
    }
    ll_emit_str(s.p, 0);
    ll_str_free(&s);
}

/* append branch placeholder and create continuation block */
static int ll_emit_branch_raw(int cond, const char *cond_ssa, int chain_next,
                              int terminate)
{
    int id, nb;
    LLBlock *blk;

    if (ll_cur_block < 0)
        ll_cur_block = ll_add_block();
    if (ll_nbranches >= ll_capbranches) {
        ll_capbranches = ll_capbranches * 2 + 16;
        ll_branches = tcc_realloc(ll_branches,
                                  ll_capbranches * sizeof(LLBranch));
    }
    id = ll_nbranches++;
    memset(&ll_branches[id], 0, sizeof(LLBranch));
    ll_branches[id].cond = cond;
    ll_branches[id].cond_ssa = cond_ssa ? ll_xstrdup(cond_ssa) : NULL;
    ll_branches[id].chain_next = chain_next;
    ll_branches[id].target_label = NULL;
    ll_branches[id].target_pos = -1;
    ll_branches[id].block = ll_cur_block;
    blk = &ll_blocks[ll_cur_block];
    ll_branches[id].inst = blk->n;
    ll_append_inst_raw(blk, NULL, 1, id);
    ind++;
    if (terminate) {
        nb = ll_add_block();
        ll_cur_block = nb;
        ll_branches[id].false_block = nb;
        ll_pos_push(nb, 0);
    } else {
        ll_branches[id].false_block = -1;
        ll_pos_push(ll_cur_block, blk->n);
    }
    return id + 1;
}

static LLPos *ll_get_pos(int a)
{
    int idx = a - ll_base_ind;
    if (idx < 0 || idx >= ll_npos) {
        tcc_error("LLVM IR target: internal jump target out of range");
    }
    return &ll_pos[idx];
}

static char *ll_label_for_pos(int a)
{
    int i;
    LLPos *p;

    p = ll_get_pos(a);
    if (p->index == 0)
        return ll_block_label(p->block);
    for (i = 0; i < ll_nlabels; i++) {
        if (ll_labels[i].pos == a)
            return ll_labels[i].label;
    }
    if (ll_nlabels >= ll_caplabels) {
        ll_caplabels = ll_caplabels * 2 + 32;
        ll_labels = tcc_realloc(ll_labels,
                                ll_caplabels * sizeof(LLPosLabel));
    }
    ll_labels[ll_nlabels].pos = a;
    ll_labels[ll_nlabels].block = p->block;
    ll_labels[ll_nlabels].index = p->index;
    ll_labels[ll_nlabels].label = ll_new_label();
    return ll_labels[ll_nlabels++].label;
}

static void ll_patch_chain_label(int t, const char *label)
{
    while (t) {
        int id = t - 1;
        LLBranch *b = &ll_branches[id];
        b->target_label = ll_xstrdup(label);
        b->target_pos = -1;
        t = b->chain_next;
    }
}

static void ll_reset_function(void)
{
    int i;
    if (!ll_active)
        return;
    for (i = 0; i < ll_nblocks; i++) {
        int j;
        for (j = 0; j < ll_blocks[i].n; j++)
            tcc_free(ll_blocks[i].inst[j].text);
        tcc_free(ll_blocks[i].inst);
    }
    tcc_free(ll_blocks);
    ll_blocks = NULL;
    ll_nblocks = ll_capblocks = 0;
    for (i = 0; i < ll_nbranches; i++) {
        tcc_free(ll_branches[i].cond_ssa);
        tcc_free(ll_branches[i].target_label);
    }
    tcc_free(ll_branches);
    ll_branches = NULL;
    ll_nbranches = ll_capbranches = 0;
    tcc_free(ll_pos);
    ll_pos = NULL;
    ll_npos = ll_cappos = 0;
    for (i = 0; i < ll_nlabels; i++)
        tcc_free(ll_labels[i].label);
    tcc_free(ll_labels);
    ll_labels = NULL;
    ll_nlabels = ll_caplabels = 0;
    tcc_free(ll_fn_name);
    ll_fn_name = NULL;
    ll_fn_dbg_id = 0;
    ll_fn_dbg_loc_line = -1;
    ll_fn_dbg_loc_id = 0;
    ll_active = 0;
    ll_cur_block = -1;
}

/* ------------------------------------------------------------------------- */
/* type helpers                                                              */

static int ll_is_float_bt(int bt)
{
    return bt == VT_FLOAT || bt == VT_DOUBLE || bt == VT_LDOUBLE;
}

static int ll_is64_type(int t)
{
    int bt = t & VT_BTYPE;
    return bt == VT_LLONG || bt == VT_PTR || bt == VT_FUNC;
}

static int ll_type_is_unsigned(int t)
{
    int bt = t & VT_BTYPE;
    if (bt == VT_PTR || bt == VT_FUNC || bt == VT_BOOL)
        return 1;
    return (t & VT_UNSIGNED) != 0;
}

static const char *ll_llvm_type(CType *t)
{
    int bt = t->t & VT_BTYPE;
    switch (bt) {
    case VT_VOID: return "void";
    case VT_BOOL:
    case VT_BYTE: return "i8";
    case VT_SHORT: return "i16";
    case VT_INT: return "i32";
    case VT_LLONG: return "i64";
    case VT_PTR:
    case VT_FUNC: return "ptr";
    case VT_FLOAT: return "float";
    case VT_DOUBLE: return "double";
    case VT_STRUCT: return "ptr";
    case VT_LDOUBLE:
        tcc_error("LLVM IR target: long double is not supported yet");
        return "double";
    default:
        tcc_error("LLVM IR target: unsupported type %d", bt);
        return "i64";
    }
}

/* ------------------------------------------------------------------------- */
/* symbol / address helpers                                                  */

static Section *ll_text_section(TCCState *s1)
{
    int i;
    for (i = 1; i < s1->nb_sections; i++) {
        Section *sec = s1->sections[i];
        if (sec && !strcmp(sec->name, ".text"))
            return sec;
    }
    for (i = 1; i < s1->nb_sections; i++) {
        Section *sec = s1->sections[i];
        if (sec && (sec->sh_flags & SHF_EXECINSTR))
            return sec;
    }
    return NULL;
}

static const char *ll_elf_sym_name_idx(TCCState *s1, int symidx)
{
    ElfSym *es = &((ElfSym *)s1->symtab->data)[symidx];
    Section *strtab = s1->symtab->link;
    return (const char *)strtab->data + es->st_name;
}

static const char *ll_sym_elf_name(Sym *sym)
{
    if (!sym)
        return "";
    if (!sym->c) {
        put_extern_sym(sym, NULL, 0, 0);
    }
    return ll_elf_sym_name_idx(tcc_state, sym->c);
}

static int ll_elf_is_func(ElfSym *es)
{
    return (es->st_info & 0xf) == STT_FUNC;
}

static char *ll_gep_i8(char *base, long long off)
{
    char *t;
    if (off == 0)
        return base;
    t = ll_newtmp();
    ll_emitf("%s = getelementptr i8, ptr %s, i64 %lld", t, base, off);
    return t;
}

static char *ll_frame_addr(long long off)
{
    char *t;
    if (off == 0)
        return ll_xstrdup("%frame_base");
    t = ll_newtmp();
    ll_emitf("%s = getelementptr i8, ptr %%frame_base, i64 %lld", t, off);
    return t;
}

static char *ll_inttoptr(char *val)
{
    char *t = ll_newtmp();
    ll_emitf("%s = inttoptr i64 %s to ptr", t, val);
    return t;
}

static char *ll_ptrtoint(char *val)
{
    char *t = ll_newtmp();
    ll_emitf("%s = ptrtoint ptr %s to i64", t, val);
    return t;
}

static int ll_exportable_sym_name(const char *name);

/* LLVM global name for a TLS symbol; exportable names keep the C name */
static char *ll_tls_sym_name(TCCState *s1, int symidx)
{
    const char *name = ll_elf_sym_name_idx(s1, symidx);
    if (ll_exportable_sym_name(name))
        return ll_xstrdup(name);
    return ll_xfmt("__ccap_tls_%d", symidx);
}

/* get the runtime thread-local address of a thread_local LLVM global */
static char *ll_tls_addr(char *global_expr)
{
    char *t = ll_newtmp();
    ll_emitf("%s = call ptr @llvm.threadlocal.address.p0(ptr %s)",
             t, global_expr);
    ll_mod_used_tls = 1;
    return t;
}

/* returns a pointer value (operand string: @name or %tN or constant expr) */
static char *ll_sym_ptr(Sym *sym, long long addend)
{
    ElfSym *es;
    const char *name;
    int shndx;
    char *base;
    long long total;

    if (!sym)
        tcc_error("LLVM IR target: null symbol reference");
    if (!sym->c)
        put_extern_sym(sym, NULL, 0, 0);
    es = elfsym(sym);
    name = ll_elf_sym_name_idx(tcc_state, sym->c);
    shndx = es->st_shndx;

    if (shndx == SHN_UNDEF) {
        if (sym->type.t & VT_TLS) {
            ll_note_extern_tls(name);
            base = ll_global_ref(name);
            base = ll_tls_addr(base);
            return ll_gep_i8(base, addend);
        }
        if ((sym->type.t & VT_BTYPE) == VT_FUNC || ll_elf_is_func(es))
            ll_note_extern_funcname(name);
        else
            ll_note_extern_global(name);
        base = ll_global_ref(name);
        return ll_gep_i8(base, addend);
    }
    if (shndx == SHN_COMMON) {
        base = ll_global_ref(name);
        return ll_gep_i8(base, addend);
    }
    if (shndx == SHN_ABS) {
        char vbuf[64];
        snprintf(vbuf, sizeof(vbuf), "%lld",
                 (long long)((unsigned long long)es->st_value + addend));
        return ll_inttoptr(ll_xstrdup(vbuf));
    }
    if (shndx > 0 && shndx < ll_s1->nb_sections) {
        Section *sec = ll_s1->sections[shndx];
        if (sec && (sec->sh_flags & SHF_TLS)) {
            char *tname = ll_tls_sym_name(ll_s1, sym->c);
            base = ll_global_ref(tname);
            tcc_free(tname);
            base = ll_tls_addr(base);
            return ll_gep_i8(base, addend);
        }
        if (sec && (sec == ll_text_section(ll_s1)
                    || (sec->sh_flags & SHF_EXECINSTR))) {
            base = ll_global_ref(name);
            return ll_gep_i8(base, addend);
        }
        base = ll_section_global(shndx);
        total = (long long)es->st_value + addend;
        return ll_gep_i8(base, total);
    }
    /* fallback: treat as named external */
    ll_note_extern_global(name);
    base = ll_global_ref(name);
    return ll_gep_i8(base, addend);
}

/* resolve an SValue to an LLVM pointer operand */
static char *ll_addr(SValue *sv)
{
    int r = sv->r;
    int base = r & VT_VALMASK;

    if (base == VT_LOCAL) {
        return ll_frame_addr((long long)sv->c.i);
    }
    if (base == VT_LLOCAL) {
        char *slot = ll_frame_addr((long long)sv->c.i);
        char *v = ll_newtmp();
        char *p;
        ll_emitf("%s = load i64, ptr %s, align 1", v, slot);
        p = ll_inttoptr(v);
        return p;
    }
    if (base == VT_CONST) {
        if (r & VT_SYM) {
            return ll_sym_ptr(sv->sym, (long long)sv->c.i);
        }
        {
            char buf[64];
            snprintf(buf, sizeof(buf), "%lld", (long long)sv->c.i);
            return ll_inttoptr(ll_xstrdup(buf));
        }
    }
    if (base < VT_CONST) {
        char *v = ll_newtmp();
        char *p;
        ll_emitf("%s = load i64, ptr %%vr%d, align 8", v, base);
        p = ll_inttoptr(v);
        return p;
    }
    tcc_error("LLVM IR target: cannot compute address of value (r=0x%x)", r);
    return ll_xstrdup("%frame_base");
}

/* ------------------------------------------------------------------------- */
/* value loading helpers                                                     */

static char *ll_fmt_i64(unsigned long long v)
{
    return ll_xfmt("%llu", v);
}

static char *ll_load_int_from_ptr(char *ptr, int type_t)
{
    int bt = type_t & VT_BTYPE;
    int uns = ll_type_is_unsigned(type_t);
    char *t, *t2, *t3;

    if (bt == VT_BYTE || bt == VT_BOOL) {
        t = ll_newtmp();
        ll_emitf("%s = load i8, ptr %s, align 1", t, ptr);
        t2 = ll_newtmp();
        if (uns)
            ll_emitf("%s = zext i8 %s to i32", t2, t);
        else
            ll_emitf("%s = sext i8 %s to i32", t2, t);
        t3 = ll_newtmp();
        ll_emitf("%s = zext i32 %s to i64", t3, t2);
        return t3;
    }
    if (bt == VT_SHORT) {
        t = ll_newtmp();
        ll_emitf("%s = load i16, ptr %s, align 1", t, ptr);
        t2 = ll_newtmp();
        if (uns)
            ll_emitf("%s = zext i16 %s to i32", t2, t);
        else
            ll_emitf("%s = sext i16 %s to i32", t2, t);
        t3 = ll_newtmp();
        ll_emitf("%s = zext i32 %s to i64", t3, t2);
        return t3;
    }
    if (bt == VT_INT) {
        t = ll_newtmp();
        ll_emitf("%s = load i32, ptr %s, align 1", t, ptr);
        t2 = ll_newtmp();
        ll_emitf("%s = zext i32 %s to i64", t2, t);
        return t2;
    }
    /* 64-bit types */
    t = ll_newtmp();
    ll_emitf("%s = load i64, ptr %s, align 1", t, ptr);
    return t;
}

static char *ll_load_double_from_ptr(char *ptr, int type_t)
{
    int bt = type_t & VT_BTYPE;
    char *t, *d;

    if (bt == VT_FLOAT) {
        t = ll_newtmp();
        ll_emitf("%s = load float, ptr %s, align 1", t, ptr);
        d = ll_newtmp();
        ll_emitf("%s = fpext float %s to double", d, t);
        return d;
    }
    if (bt == VT_DOUBLE) {
        d = ll_newtmp();
        ll_emitf("%s = load double, ptr %s, align 1", d, ptr);
        return d;
    }
    tcc_error("LLVM IR target: long double is not supported yet");
    return ll_xstrdup("0.0");
}

static char *ll_cmp_bool_from_slot(void)
{
    char *t = ll_newtmp();
    ll_emitf("%s = load i1, ptr %%cmp_slot, align 1", t);
    return t;
}

static char *ll_cmp_bool(int op)
{
    char *v = ll_cmp_bool_from_slot();
    if (op != ll_last_cmp_op) {
        if (op == (ll_last_cmp_op ^ 1)) {
            char *n = ll_newtmp();
            ll_emitf("%s = xor i1 %s, true", n, v);
            return n;
        }
        tcc_error("LLVM IR target: unsupported comparison materialization");
    }
    return v;
}

static char *ll_load_double_value(SValue *sv)
{
    int r = sv->r;
    int base = r & VT_VALMASK;
    int bt = sv->type.t & VT_BTYPE;

    if (bt == VT_LDOUBLE)
        tcc_error("LLVM IR target: long double is not supported yet");
    if (r & VT_LVAL) {
        char *addr = ll_addr(sv);
        return ll_load_double_from_ptr(addr, sv->type.t);
    }
    if (base == VT_CONST) {
        double d;
        unsigned long long bits;
        char *t;
        if (bt == VT_FLOAT)
            d = (double)sv->c.f;
        else if (bt == VT_DOUBLE)
            d = sv->c.d;
        else {
            tcc_error("LLVM IR target: invalid floating point constant");
            d = 0.0;
        }
        memcpy(&bits, &d, sizeof(bits));
        t = ll_newtmp();
        ll_emitf("%s = bitcast i64 0x%016llx to double", t, bits);
        return t;
    }
    if (base >= 0 && base < NB_REGS && (reg_classes[base] & RC_FLOAT)) {
        char *t = ll_newtmp();
        ll_emitf("%s = load double, ptr %%vr%d, align 8", t, base);
        return t;
    }
    tcc_error("LLVM IR target: cannot load floating value");
    return ll_xstrdup("0.0");
}

static char *ll_materialize_vtjmp(SValue *sv)
{
    int v = sv->r & VT_VALMASK;
    int val_not_taken = v & 1;   /* VT_JMP=0x34 -> 0, VT_JMPI=0x35 -> 1 */
    int chain = sv->c.i;
    int br_a, br_b;
    int taken_block, after_block;
    char *label_after;
    char *res;

    if (nocode_wanted & ~0x20000000)
        return ll_xstrdup("0");
    if (nocode_wanted & 0x20000000) {
        /* mirrored from x86 backend: gsym(fc) clears CODE_OFF and makes
           the materialization code reachable */
        if (!chain)
            return ll_xstrdup("0");
        {
        int curblk = ll_cur_block;
        char *curlabel;
        LLStr line;
        nocode_wanted &= ~0x20000000;
        curlabel = ll_block_label(curblk);
        ll_patch_chain_label(chain, curlabel);
        ll_str_init(&line);
        ll_str_addf(&line, "store i64 %d, ptr %%vjmp_slot, align 8",
                    val_not_taken ^ 1);
        ll_emit_str(line.p, 0);
        ll_str_free(&line);
        br_a = ll_emit_branch_raw(0, NULL, 0, 1);
        after_block = ll_cur_block;
        label_after = ll_block_label(after_block);
        ll_patch_chain_label(br_a, label_after);
        res = ll_newtmp();
        ll_emitf("%s = load i64, ptr %%vjmp_slot, align 8", res);
        return res;
        }
    }

    /* current block: value = val_not_taken, jump to after */
    {
        LLStr line;
        ll_str_init(&line);
        ll_str_addf(&line, "store i64 %d, ptr %%vjmp_slot, align 8",
                    val_not_taken);
        ll_emit_str(line.p, 0);
        ll_str_free(&line);
    }
    br_a = ll_emit_branch_raw(0, NULL, 0, 1);
    taken_block = ll_cur_block;
    ll_patch_chain_label(chain, ll_block_label(taken_block));

    /* taken block */
    {
        LLStr line;
        ll_str_init(&line);
        ll_str_addf(&line, "store i64 %d, ptr %%vjmp_slot, align 8",
                    val_not_taken ^ 1);
        ll_emit_str(line.p, 0);
        ll_str_free(&line);
    }
    br_b = ll_emit_branch_raw(0, NULL, 0, 1);
    after_block = ll_cur_block;
    label_after = ll_block_label(after_block);
    ll_patch_chain_label(br_a, label_after);
    ll_patch_chain_label(br_b, label_after);

    res = ll_newtmp();
    ll_emitf("%s = load i64, ptr %%vjmp_slot, align 8", res);
    return res;
}

static char *ll_load_int_value(SValue *sv)
{
    int r = sv->r;
    int base = r & VT_VALMASK;
    int bt = sv->type.t & VT_BTYPE;

    if (nocode_wanted) {
        if (!((nocode_wanted & ~0x20000000) == 0
              && (base == VT_JMP || base == VT_JMPI)))
            return ll_xstrdup("0");
    }
    if (ll_is_float_bt(bt)) {
        tcc_error("LLVM IR target: floating value used as integer");
    }
    if (r & VT_LVAL) {
        char *addr = ll_addr(sv);
        return ll_load_int_from_ptr(addr, sv->type.t);
    }
    if (base == VT_CONST) {
        if (r & VT_SYM) {
            char *p = ll_sym_ptr(sv->sym, (long long)sv->c.i);
            return ll_ptrtoint(p);
        }
        if (ll_is64_type(sv->type.t))
            return ll_fmt_i64((unsigned long long)sv->c.i);
        return ll_fmt_i64((unsigned long long)(uint32_t)sv->c.i);
    }
    if (base == VT_LOCAL) {
        char *p = ll_frame_addr((long long)sv->c.i);
        return ll_ptrtoint(p);
    }
    if (base == VT_LLOCAL) {
        char *slot = ll_frame_addr((long long)sv->c.i);
        char *t = ll_newtmp();
        ll_emitf("%s = load i64, ptr %s, align 1", t, slot);
        return t;
    }
    if (base == VT_CMP) {
        int op = sv->cmp_op ? sv->cmp_op : (int)sv->c.i;
        char *b = ll_cmp_bool(op);
        char *z = ll_newtmp();
        ll_emitf("%s = zext i1 %s to i64", z, b);
        return z;
    }
    if (base == VT_JMP || base == VT_JMPI) {
        return ll_materialize_vtjmp(sv);
    }
    if (base >= 0 && base < NB_REGS) {
        if (reg_classes[base] & RC_FLOAT) {
            tcc_error("LLVM IR target: float register used as integer");
        }
        {
            char *t = ll_newtmp();
            ll_emitf("%s = load i64, ptr %%vr%d, align 8", t, base);
            return t;
        }
    }
    tcc_error("LLVM IR target: cannot load integer value (r=0x%x)", r);
    return ll_xstrdup("0");
}

/* ------------------------------------------------------------------------- */
/* backend hooks: basic code emission                                        */

static void llvm_not_implemented(const char *what)
{
    tcc_error("LLVM IR target: %s is not implemented yet", what);
}

ST_FUNC void relocate(TCCState *s1, ElfW_Rel *rel, int type,
                      unsigned char *ptr, addr_t addr, addr_t val)
{
    (void)s1;
    (void)rel;
    (void)type;
    (void)ptr;
    (void)addr;
    (void)val;
    tcc_error("LLVM IR target: native relocation is not supported");
}

ST_FUNC void gen_fill_nops(int bytes)
{
    (void)bytes;
}

ST_FUNC void o(unsigned int c)
{
    (void)c;
    llvm_not_implemented("raw machine code output");
}

ST_FUNC void gsym_addr(int t, int a)
{
    char *label;
    if (!t)
        return;
    if (!ll_active)
        return;
    label = ll_label_for_pos(a);
    ll_patch_chain_label(t, label);
}

ST_FUNC void gjmp_addr(int a)
{
    int br;
    char *label;
    if (nocode_wanted || !ll_active)
        return;
    br = ll_emit_branch_raw(0, NULL, 0, 1);
    label = ll_label_for_pos(a);
    ll_patch_chain_label(br, label);
}

ST_FUNC int gjmp(int t)
{
    if (nocode_wanted || !ll_active)
        return t;
    return ll_emit_branch_raw(0, NULL, t, 1);
}

ST_FUNC int gjmp_append(int n, int t)
{
    int cur;
    if (!n)
        return t;
    cur = n;
    while (ll_branches[cur - 1].chain_next)
        cur = ll_branches[cur - 1].chain_next;
    ll_branches[cur - 1].chain_next = t;
    return n;
}

ST_FUNC int gjmp_cond(int op, int t)
{
    int invert;
    char *cmpv, *cond, *cond2;
    if (nocode_wanted || !ll_active)
        return t;
    if (op == ll_last_cmp_op)
        invert = 0;
    else if (op == (ll_last_cmp_op ^ 1))
        invert = 1;
    else {
        tcc_error("LLVM IR target: unsupported branch condition");
        invert = 0;
    }
    cmpv = ll_cmp_bool_from_slot();
    if (invert) {
        cond2 = ll_newtmp();
        ll_emitf("%s = xor i1 %s, true", cond2, cmpv);
        cond = cond2;
    } else {
        cond = cmpv;
    }
    return ll_emit_branch_raw(1, cond, t, 1);
}

ST_FUNC void ggoto(void)
{
    llvm_not_implemented("computed goto");
}

/* ------------------------------------------------------------------------- */
/* load/store                                                                */

ST_FUNC void load(int r, SValue *sv)
{
    int rr = r & VT_VALMASK;
    int bt = sv->type.t & VT_BTYPE;

    if (nocode_wanted) {
        int base = sv->r & VT_VALMASK;
        if (!((nocode_wanted & ~0x20000000) == 0
              && (base == VT_JMP || base == VT_JMPI)))
            return;
    }
    if (rr < 0 || rr >= NB_REGS) {
        tcc_error("LLVM IR target: bad virtual register %d", rr);
        return;
    }
    if (reg_classes[rr] & RC_FLOAT) {
        char *v = ll_load_double_value(sv);
        ll_emitf("store double %s, ptr %%vr%d, align 8", v, rr);
    } else {
        char *v;
        if (ll_is_float_bt(bt)) {
            tcc_error("LLVM IR target: float value loaded into integer register");
            return;
        }
        v = ll_load_int_value(sv);
        ll_emitf("store i64 %s, ptr %%vr%d, align 8", v, rr);
    }
}

ST_FUNC void store(int r, SValue *v)
{
    int rr = r & VT_VALMASK;
    int bt = v->type.t & VT_BTYPE;
    char *addr;

    if (nocode_wanted)
        return;
    if (rr < 0 || rr >= NB_REGS) {
        tcc_error("LLVM IR target: bad virtual register %d", rr);
        return;
    }
    addr = ll_addr(v);
    if (bt == VT_FLOAT || bt == VT_DOUBLE) {
        char *d = ll_newtmp();
        if ((reg_classes[rr] & RC_FLOAT) == 0) {
            tcc_error("LLVM IR target: integer register stored as float");
            return;
        }
        ll_emitf("%s = load double, ptr %%vr%d, align 8", d, rr);
        if (bt == VT_FLOAT) {
            char *f = ll_newtmp();
            ll_emitf("%s = fptrunc double %s to float", f, d);
            ll_emitf("store float %s, ptr %s, align 1", f, addr);
        } else {
            ll_emitf("store double %s, ptr %s, align 1", d, addr);
        }
        return;
    }
    if (bt == VT_LDOUBLE) {
        tcc_error("LLVM IR target: long double is not supported yet");
        return;
    }
    if (bt == VT_STRUCT) {
        tcc_error("LLVM IR target: cannot store struct without copy");
        return;
    }
    {
        char *val = ll_newtmp();
        if (reg_classes[rr] & RC_FLOAT) {
            tcc_error("LLVM IR target: float register stored as integer");
            return;
        }
        ll_emitf("%s = load i64, ptr %%vr%d, align 8", val, rr);
        if (bt == VT_BYTE || bt == VT_BOOL) {
            char *tr = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i8", tr, val);
            ll_emitf("store i8 %s, ptr %s, align 1", tr, addr);
        } else if (bt == VT_SHORT) {
            char *tr = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i16", tr, val);
            ll_emitf("store i16 %s, ptr %s, align 1", tr, addr);
        } else if (bt == VT_INT) {
            char *tr = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i32", tr, val);
            ll_emitf("store i32 %s, ptr %s, align 1", tr, addr);
        } else {
            ll_emitf("store i64 %s, ptr %s, align 1", val, addr);
        }
    }
}

ST_FUNC void gen_struct_copy(int size)
{
    int r1, r2;
    char *d, *s, *di, *si;
    if (!nocode_wanted) {
        gv2(RC_INT, RC_INT);
        r1 = vtop[-1].r & VT_VALMASK;
        r2 = vtop->r & VT_VALMASK;
        d = ll_newtmp();
        s = ll_newtmp();
        ll_emitf("%s = load i64, ptr %%vr%d, align 8", d, r1);
        ll_emitf("%s = load i64, ptr %%vr%d, align 8", s, r2);
        di = ll_inttoptr(d);
        si = ll_inttoptr(s);
        ll_emitf("call void @llvm.memmove.p0.p0.i64(ptr %s, ptr %s, i64 %d, i1 false)",
                 di, si, size);
        ll_mod_used_memcpy = 1;
    } else {
        gv2(RC_INT, RC_INT);
    }
    vpop();
    vpop();
}

/* ------------------------------------------------------------------------- */
/* function prolog / epilog / calls                                          */

static const char *ll_int_llvm_type(int bytes)
{
    switch (bytes) {
    case 1: return "i8";
    case 2: return "i16";
    case 4: return "i32";
    default: return "i64";
    }
}

/* Windows x64 passes/returns structs of size 1,2,4,8 as integers. */
static int ll_small_struct_abi_size(CType *t)
{
#ifdef TCC_TARGET_PE
    int align, size;
    if ((t->t & VT_BTYPE) != VT_STRUCT)
        return 0;
    size = type_size(t, &align);
    if (size == 1 || size == 2 || size == 4 || size == 8)
        return size;
    return 0;
#else
    (void)t;
    return 0;
#endif
}

ST_FUNC int gfunc_sret(CType *vt, int variadic, CType *ret,
                       int *ret_align, int *regsize)
{
    int size;
    (void)variadic;
    if (ret_align)
        *ret_align = 1;
    if (regsize)
        *regsize = 8;
    if (ret) {
        ret->ref = NULL;
        ret->t = VT_VOID;
    }
    if ((vt->t & VT_BTYPE) != VT_STRUCT)
        return 0;
    size = ll_small_struct_abi_size(vt);
    if (size) {
        int rt;
        if (size == 1)
            rt = VT_BYTE | VT_UNSIGNED;
        else if (size == 2)
            rt = VT_SHORT | VT_UNSIGNED;
        else if (size == 4)
            rt = VT_INT | VT_UNSIGNED;
        else
            rt = VT_LLONG | VT_UNSIGNED;
        if (ret)
            ret->t = rt;
        return 1;
    }
    return 0;
}

static char *ll_param_llvm_type(CType *t)
{
    if ((t->t & VT_BTYPE) == VT_STRUCT) {
        int size = ll_small_struct_abi_size(t);
        if (size)
            return ll_xstrdup(ll_int_llvm_type(size));
        return ll_xstrdup("ptr");
    }
    return ll_xstrdup(ll_llvm_type(t));
}

ST_FUNC void gfunc_prolog(Sym *func_sym)
{
    CType *ft = &func_sym->type;
    Sym *fsym = ft->ref;
    Sym *p;
    int param_idx = 0;
    int ret_bt = fsym ? (fsym->type.t & VT_BTYPE)
                      : (ft->ref->type.t & VT_BTYPE);
    ElfSym *fes;

    ll_module_ensure(tcc_state);
    if (ll_active)
        ll_reset_function();

    ll_s1 = tcc_state;
    ll_fn_sym = func_sym;
    ll_fn_ret = fsym ? fsym->type : ft->ref->type;
    ll_fn_struct_ret = 0;
    ll_fn_small_ret_size = 0;
    if (ret_bt == VT_STRUCT) {
        CType sret_type;
        int ret_nregs = gfunc_sret(&ll_fn_ret, 0, &sret_type, NULL, NULL);
        if (ret_nregs > 0) {
            int align;
            ll_fn_small_ret_size = type_size(&ll_fn_ret, &align);
        } else {
            ll_fn_struct_ret = 1;
        }
    }
    ll_fn_variadic = fsym && fsym->f.func_type == FUNC_ELLIPSIS;
    ll_fn_old = fsym && fsym->f.func_type == FUNC_OLD;
#ifndef TCC_TARGET_PE
    if (ll_fn_variadic)
        tcc_error("LLVM IR target: defining variadic functions is only supported on Windows x64");
#endif

    if (!func_sym->c)
        put_extern_sym(func_sym, cur_text_section, ind, 0);
    fes = elfsym(func_sym);
    ll_fn_internal = fes && ((fes->st_info >> 4) == STB_LOCAL);
    ll_fn_name = ll_xstrdup(fes ? ll_elf_sym_name_idx(tcc_state, func_sym->c)
                                : get_tok_str(func_sym->v, NULL));

    ll_blocks = NULL;
    ll_nblocks = ll_capblocks = 0;
    ll_branches = NULL;
    ll_nbranches = ll_capbranches = 0;
    ll_pos = NULL;
    ll_npos = ll_cappos = 0;
    ll_labels = NULL;
    ll_nlabels = ll_caplabels = 0;
    ll_tmp_id = 0;
    ll_lbl_id = 0;
    ll_last_cmp_op = 0;
    ll_fn_dbg_id = 0;
    ll_fn_dbg_loc_line = -1;
    ll_fn_dbg_loc_id = 0;
    ll_base_ind = ind;
    ll_active = 1;
    ll_cur_block = ll_add_block();
    ll_pos_push(ll_cur_block, 0);
    if (ll_dbg_enabled || (ll_s1 && ll_s1->do_debug)) {
        ll_dbg_enabled = 1;
        ll_dbg_ensure_fn();
    }

    loc = 0;
    func_vc = 0;
    func_var = ll_fn_variadic;

    /* hidden struct return pointer parameter */
    if (ll_fn_struct_ret) {
        int slot;
        char *pv, *slotp;
        loc = (loc - PTR_SIZE) & -PTR_SIZE;
        slot = loc;
        func_vc = slot;
        slotp = ll_frame_addr(slot);
        pv = ll_newtmp();
        ll_emitf("%s = ptrtoint ptr %%p%d to i64", pv, param_idx);
        ll_emitf("store i64 %s, ptr %s, align 1", pv, slotp);
        param_idx++;
    }

    /* parameters */
    for (p = fsym ? fsym->next : NULL; p; p = p->next) {
        int bt = p->type.t & VT_BTYPE;
        int size, align, slot;
        size = type_size(&p->type, &align);
        if (bt == VT_STRUCT) {
            int small = ll_small_struct_abi_size(&p->type);
            if (small) {
                char *slotp;
                if (size < 1)
                    size = 1;
                if (align < 1)
                    align = 1;
                loc = (loc - size) & -align;
                slot = loc;
                gfunc_set_param(p, slot, 0);
                slotp = ll_frame_addr(slot);
                ll_emitf("store %s %%p%d, ptr %s, align 1",
                         ll_int_llvm_type(small), param_idx, slotp);
                param_idx++;
                continue;
            }
            {
                char *pv, *slotp;
                loc = (loc - PTR_SIZE) & -PTR_SIZE;
                slot = loc;
                gfunc_set_param(p, slot, 1);
                slotp = ll_frame_addr(slot);
                pv = ll_newtmp();
                ll_emitf("%s = ptrtoint ptr %%p%d to i64", pv, param_idx);
                ll_emitf("store i64 %s, ptr %s, align 1", pv, slotp);
                param_idx++;
                continue;
            }
        }
        if (bt == VT_LDOUBLE)
            tcc_error("LLVM IR target: long double is not supported yet");
        if (size < 1)
            size = 1;
        if (align < 1)
            align = 1;
        loc = (loc - size) & -align;
        slot = loc;
        gfunc_set_param(p, slot, 0);
        {
            char *slotp = ll_frame_addr(slot);
            if (bt == VT_FLOAT) {
                ll_emitf("store float %%p%d, ptr %s, align 1", param_idx, slotp);
            } else if (bt == VT_DOUBLE) {
                ll_emitf("store double %%p%d, ptr %s, align 1", param_idx, slotp);
            } else if (bt == VT_PTR || bt == VT_FUNC) {
                char *pv = ll_newtmp();
                ll_emitf("%s = ptrtoint ptr %%p%d to i64", pv, param_idx);
                ll_emitf("store i64 %s, ptr %s, align 1", pv, slotp);
            } else if (bt == VT_BYTE || bt == VT_BOOL) {
                ll_emitf("store i8 %%p%d, ptr %s, align 1", param_idx, slotp);
            } else if (bt == VT_SHORT) {
                ll_emitf("store i16 %%p%d, ptr %s, align 1", param_idx, slotp);
            } else if (bt == VT_INT) {
                ll_emitf("store i32 %%p%d, ptr %s, align 1", param_idx, slotp);
            } else {
                ll_emitf("store i64 %%p%d, ptr %s, align 1", param_idx, slotp);
            }
        }
        param_idx++;
    }

#ifdef CONFIG_TCC_BCHECK
    if (tcc_state->do_bounds_check)
        tcc_error("LLVM IR target: bounds checking is not supported");
#endif
}

/* append a terminator instruction described by printf format */
static void ll_emit_termf(const char *fmt, ...)
{
    LLStr s;
    va_list ap;
    char buf[2048];
    int n;

    if (nocode_wanted)
        return;
    ll_str_init(&s);
    va_start(ap, fmt);
#ifdef _MSC_VER
    n = _vsnprintf(buf, sizeof(buf), fmt, ap);
#else
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
#endif
    va_end(ap);
    if (n < 0)
        n = (int)strlen(buf);
    if (n < (int)sizeof(buf)) {
        ll_str_addn(&s, buf, n);
    } else {
        char *big = tcc_malloc(n + 1);
        va_start(ap, fmt);
#ifdef _MSC_VER
        _vsnprintf(big, n + 1, fmt, ap);
#else
        vsnprintf(big, n + 1, fmt, ap);
#endif
        va_end(ap);
        ll_str_addn(&s, big, n);
        tcc_free(big);
    }
    ll_emit_str(s.p, 1);
    ll_str_free(&s);
}

/* ------------------------------------------------------------------------- */
/* function call generation                                                  */

static char *ll_build_call_ftype_list(Sym *fsym, int has_sret)
{
    LLStr s;
    Sym *p;
    int n = 0;
    ll_str_init(&s);
    if (has_sret) {
        ll_str_add(&s, "ptr");
        n = 1;
    }
    for (p = fsym ? fsym->next : NULL; p; p = p->next) {
        char *ty = ll_param_llvm_type(&p->type);
        if (n)
            ll_str_add(&s, ", ");
        ll_str_add(&s, ty);
        tcc_free(ty);
        n++;
    }
    if (fsym && fsym->f.func_type == FUNC_ELLIPSIS) {
        if (n)
            ll_str_add(&s, ", ");
        ll_str_add(&s, "...");
    }
    if (!s.p)
        return ll_xstrdup("");
    return s.p;
}

static char *ll_build_call_ftype_from_args(char **argtypes, int nb_args,
                                           int has_sret)
{
    LLStr s;
    int i;
    int n = 0;
    ll_str_init(&s);
    if (has_sret && nb_args > 0) {
        ll_str_add(&s, "ptr");
        n = 1;
        i = 1;
    } else {
        i = 0;
    }
    for (; i < nb_args; i++) {
        if (n)
            ll_str_add(&s, ", ");
        ll_str_add(&s, argtypes[i] ? argtypes[i] : "i64");
        n++;
    }
    return s.p ? s.p : ll_xstrdup("");
}

static char *ll_build_param_defs(CType *ft, Sym *fsym, int has_sret)
{
    LLStr s;
    Sym *p;
    int n = 0;
    (void)ft;
    ll_str_init(&s);
    if (has_sret) {
        ll_str_add(&s, "ptr %p0");
        n = 1;
    }
    for (p = fsym ? fsym->next : NULL; p; p = p->next) {
        char *ty = ll_param_llvm_type(&p->type);
        if (n)
            ll_str_add(&s, ", ");
        ll_str_addf(&s, "%s %%p%d", ty, n);
        tcc_free(ty);
        n++;
    }
    if (fsym && fsym->f.func_type == FUNC_ELLIPSIS) {
        if (n)
            ll_str_add(&s, ", ");
        ll_str_add(&s, "...");
    }
    return s.p ? s.p : ll_xstrdup("");
}

/* compare an atomic helper op substring with a literal operation name */
static int ll_atomic_op_eq(const char *op, int len, const char *lit)
{
    return (int)strlen(lit) == len && !strncmp(op, lit, len);
}

/* extend an atomic result of byte size to the i64 virtual-register width */
static char *ll_atomic_result_i64(char *val, int size)
{
    char *z;
    if (size == 8)
        return val;
    z = ll_newtmp();
    ll_emitf("%s = zext %s %s to i64", z, ll_int_llvm_type(size), val);
    return z;
}

/* convert an atomic call operand to the integer type for its byte size */
static char *ll_atomic_operand(const char *val, const char *ty, int size)
{
    const char *dst = ll_int_llvm_type(size);
    char *iv, *cv;
    if (ty && !strcmp(ty, "ptr")) {
        iv = ll_newtmp();
        ll_emitf("%s = ptrtoint ptr %s to i64", iv, val);
        if (size == 8)
            return iv;
        cv = ll_newtmp();
        ll_emitf("%s = trunc i64 %s to %s", cv, iv, dst);
        return cv;
    }
    if (ty && !strcmp(ty, dst))
        return (char *)val;
    if (size == 8) {
        iv = ll_newtmp();
        if (ty && ty[0] == 'i' && atoi(ty + 1) < 64)
            ll_emitf("%s = zext %s %s to i64", iv, ty, val);
        else
            ll_emitf("%s = add i64 %s, 0", iv, val);
        return iv;
    }
    iv = ll_newtmp();
    if (ty && ty[0] == 'i' && atoi(ty + 1) > size * 8)
        ll_emitf("%s = trunc %s %s to %s", iv, ty, val, dst);
    else if (ty && ty[0] == 'i')
        ll_emitf("%s = trunc %s %s to %s", iv, ty, val, dst);
    else
        ll_emitf("%s = trunc i64 %s to %s", iv, val, dst);
    return iv;
}

/* Lower a direct __atomic_<op>_<size> helper call inline to LLVM atomics.
   Returns 1 when handled, setting *out_val to the i64 result or NULL for void. */
static int ll_try_emit_atomic(const char *name, char **argvals,
                              char **argtypes, int nb_args,
                              char **out_val)
{
    const char *p = name + 9; /* after "__atomic_" */
    const char *us = strrchr(p, '_');
    const char *op;
    int oplen, size, align;
    const char *ity;
    char *addr;
    char *val, *old, *res;

    *out_val = NULL;
    if (!us || us == p)
        return 0;
    size = atoi(us + 1);
    if (size != 1 && size != 2 && size != 4 && size != 8)
        return 0;
    oplen = (int)(us - p);
    op = p;
    ity = ll_int_llvm_type(size);
    align = size;
    if (nb_args < 1 || !argtypes[0] || strcmp(argtypes[0], "ptr"))
        return 0;
    addr = argvals[0];

    if (ll_atomic_op_eq(op, oplen, "store")) {
        if (nb_args < 2)
            return 0;
        val = ll_atomic_operand(argvals[1], argtypes[1], size);
        ll_emitf("store atomic %s %s, ptr %s seq_cst, align %d",
                 ity, val, addr, align);
        return 1;
    }
    if (ll_atomic_op_eq(op, oplen, "load")) {
        old = ll_newtmp();
        ll_emitf("%s = load atomic %s, ptr %s seq_cst, align %d",
                 old, ity, addr, align);
        *out_val = ll_atomic_result_i64(old, size);
        return 1;
    }
    if (ll_atomic_op_eq(op, oplen, "exchange")) {
        if (nb_args < 2)
            return 0;
        val = ll_atomic_operand(argvals[1], argtypes[1], size);
        old = ll_newtmp();
        ll_emitf("%s = atomicrmw xchg ptr %s, %s %s seq_cst, align %d",
                 old, addr, ity, val, align);
        *out_val = ll_atomic_result_i64(old, size);
        return 1;
    }
    if (ll_atomic_op_eq(op, oplen, "compare_exchange")) {
        char *exp_ptr, *exp, *cm, *oldv, *succ, *z;
        if (nb_args < 3 || !argtypes[1] || strcmp(argtypes[1], "ptr"))
            return 0;
        exp_ptr = argvals[1];
        val = ll_atomic_operand(argvals[2], argtypes[2], size);
        exp = ll_newtmp();
        cm = ll_newtmp();
        oldv = ll_newtmp();
        succ = ll_newtmp();
        ll_emitf("%s = load %s, ptr %s, align 1", exp, ity, exp_ptr);
        ll_emitf("%s = cmpxchg ptr %s, %s %s, %s %s seq_cst seq_cst, align %d",
                 cm, addr, ity, exp, ity, val, align);
        ll_emitf("%s = extractvalue { %s, i1 } %s, 0", oldv, ity, cm);
        ll_emitf("%s = extractvalue { %s, i1 } %s, 1", succ, ity, cm);
        ll_emitf("store %s %s, ptr %s, align 1", ity, oldv, exp_ptr);
        z = ll_newtmp();
        ll_emitf("%s = zext i1 %s to i64", z, succ);
        *out_val = z;
        return 1;
    }
    {
        const char *llop = NULL;
        int return_new = 0;
        if (ll_atomic_op_eq(op, oplen, "fetch_add")) { llop = "add"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "fetch_sub")) { llop = "sub"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "fetch_or")) { llop = "or"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "fetch_xor")) { llop = "xor"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "fetch_and")) { llop = "and"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "fetch_nand")) { llop = "nand"; return_new = 0; }
        else if (ll_atomic_op_eq(op, oplen, "add_fetch")) { llop = "add"; return_new = 1; }
        else if (ll_atomic_op_eq(op, oplen, "sub_fetch")) { llop = "sub"; return_new = 1; }
        else if (ll_atomic_op_eq(op, oplen, "or_fetch")) { llop = "or"; return_new = 1; }
        else if (ll_atomic_op_eq(op, oplen, "xor_fetch")) { llop = "xor"; return_new = 1; }
        else if (ll_atomic_op_eq(op, oplen, "and_fetch")) { llop = "and"; return_new = 1; }
        else if (ll_atomic_op_eq(op, oplen, "nand_fetch")) { llop = "nand"; return_new = 1; }
        if (!llop)
            return 0;
        if (nb_args < 2)
            return 0;
        val = ll_atomic_operand(argvals[1], argtypes[1], size);
        old = ll_newtmp();
        ll_emitf("%s = atomicrmw %s ptr %s, %s %s seq_cst, align %d",
                 old, llop, addr, ity, val, align);
        res = old;
        if (return_new) {
            char *n = ll_newtmp();
            if (!strcmp(llop, "add"))
                ll_emitf("%s = add %s %s, %s", n, ity, old, val);
            else if (!strcmp(llop, "sub"))
                ll_emitf("%s = sub %s %s, %s", n, ity, old, val);
            else if (!strcmp(llop, "or"))
                ll_emitf("%s = or %s %s, %s", n, ity, old, val);
            else if (!strcmp(llop, "xor"))
                ll_emitf("%s = xor %s %s, %s", n, ity, old, val);
            else if (!strcmp(llop, "and"))
                ll_emitf("%s = and %s %s, %s", n, ity, old, val);
            else {
                char *t = ll_newtmp();
                ll_emitf("%s = and %s %s, %s", t, ity, old, val);
                ll_emitf("%s = xor %s %s, -1", n, ity, t);
            }
            res = n;
        }
        *out_val = ll_atomic_result_i64(res, size);
        return 1;
    }
}

ST_FUNC void gfunc_call(int nb_args)
{
    CType ftype;
    Sym *fsym;
    Sym *fsym_dev;
    CType ret_type;
    int ret_bt;
    int has_sret;
    int small_ret_size = 0;
    int i;
    char **argvals;
    char **argtypes;
    char *callee;
    char *ftype_list;
    char *ret_ll;
    LLStr callbuf;
    char *retname = NULL;
    int direct = 0;
    int unknown_proto = 0;
    int param_count;
    Sym **params;
    int nparams = 0;
    Sym *p;

    if (nocode_wanted) {
        vtop -= nb_args + 1;
        return;
    }

    ftype = vtop[-nb_args].type;
    fsym_dev = ftype.ref;
    fsym = fsym_dev;
    ret_type = fsym ? fsym->type : ftype;
    ret_bt = ret_type.t & VT_BTYPE;
    if (!fsym)
        ret_bt = VT_VOID;
    has_sret = 0;
    if (ret_bt == VT_STRUCT) {
        small_ret_size = ll_small_struct_abi_size(&ret_type);
        if (!small_ret_size)
            has_sret = 1;
    }

    ll_module_ensure(tcc_state);

    /* collect prototype parameter symbols */
    for (p = fsym ? fsym->next : NULL; p; p = p->next)
        nparams++;
    params = nparams ? tcc_malloc(nparams * sizeof(Sym *)) : NULL;
    i = 0;
    for (p = fsym ? fsym->next : NULL; p; p = p->next)
        params[i++] = p;
    param_count = nparams;
    unknown_proto = (!fsym || (fsym->f.func_type == FUNC_OLD && !fsym->next));

    save_regs(nb_args);

    argvals = tcc_mallocz((nb_args + 1) * sizeof(char *));
    argtypes = tcc_mallocz((nb_args + 1) * sizeof(char *));

    /* evaluate arguments from last to first, popping each */
    for (i = nb_args - 1; i >= 0; i--) {
        SValue *sv = vtop;
        int arg_i = i;
        int proto_idx;
        CType expected;
        int exp_bt;
        int is_extra;
        int is_sret_arg = 0;

        proto_idx = arg_i - (has_sret ? 1 : 0);
        is_extra = 0;
        memset(&expected, 0, sizeof(expected));
        if (has_sret && arg_i == 0) {
            is_sret_arg = 1;
            expected.t = VT_PTR;
        } else if (proto_idx >= 0 && proto_idx < param_count) {
            expected = params[proto_idx]->type;
        } else {
            expected = sv->type;
            is_extra = 1;
        }
        exp_bt = expected.t & VT_BTYPE;
        if (is_extra && !(sv->r & VT_LVAL) && exp_bt != VT_STRUCT) {
            int b0 = sv->r & VT_VALMASK;
            if (b0 == VT_LOCAL
                || (b0 == VT_CONST && (sv->r & VT_SYM))) {
                exp_bt = VT_PTR;
                expected.t = VT_PTR;
            }
        }

        if (is_sret_arg) {
            /* hidden struct return pointer; SValue is an address value */
            char *iv = ll_load_int_value(sv);
            argtypes[i] = ll_xstrdup("ptr");
            argvals[i] = ll_inttoptr(iv);
        } else if (exp_bt == VT_STRUCT) {
            int size, align, slot;
            int small = ll_small_struct_abi_size(&expected);
            char *src;
            size = type_size(&expected, &align);
            if (size < 1) size = 1;
            if (align < 1) align = 1;
            src = ll_addr(sv);
            if (small) {
                char *lv = ll_newtmp();
                ll_emitf("%s = load %s, ptr %s, align 1", lv,
                         ll_int_llvm_type(small), src);
                argtypes[i] = ll_xstrdup(ll_int_llvm_type(small));
                argvals[i] = lv;
            } else {
                /* pass a private copy of the struct via pointer */
                char *dst;
                loc = (loc - size) & -align;
                slot = loc;
                dst = ll_frame_addr(slot);
                ll_emitf("call void @llvm.memmove.p0.p0.i64(ptr %s, ptr %s, i64 %d, i1 false)",
                         dst, src, size);
                ll_mod_used_memcpy = 1;
                argtypes[i] = ll_xstrdup("ptr");
                argvals[i] = dst;
            }
        } else if (ll_is_float_bt(exp_bt)) {
            char *dv;
            if (exp_bt == VT_LDOUBLE)
                tcc_error("LLVM IR target: long double is not supported yet");
            gv(RC_FLOAT);
            {
                int rr = vtop->r & VT_VALMASK;
                dv = ll_newtmp();
                ll_emitf("%s = load double, ptr %%vr%d, align 8", dv, rr);
            }
            if (exp_bt == VT_FLOAT) {
                char *fv = ll_newtmp();
                ll_emitf("%s = fptrunc double %s to float", fv, dv);
                argtypes[i] = ll_xstrdup("float");
                argvals[i] = fv;
            } else {
                argtypes[i] = ll_xstrdup("double");
                argvals[i] = dv;
            }
        } else if (exp_bt == VT_PTR || exp_bt == VT_FUNC) {
            char *iv;
            gv(RC_INT);
            {
                int rr = vtop->r & VT_VALMASK;
                iv = ll_newtmp();
                ll_emitf("%s = load i64, ptr %%vr%d, align 8", iv, rr);
            }
            argtypes[i] = ll_xstrdup("ptr");
            argvals[i] = ll_inttoptr(iv);
        } else {
            char *iv;
            const char *ty;
            /* integer argument */
            gv(RC_INT);
            {
                int rr = vtop->r & VT_VALMASK;
                iv = ll_newtmp();
                ll_emitf("%s = load i64, ptr %%vr%d, align 8", iv, rr);
            }
            if (!is_extra) {
                ty = ll_llvm_type(&expected);
            } else {
                /* default argument promotions */
                if (exp_bt == VT_BYTE || exp_bt == VT_BOOL) {
                    ty = "i32";
                    expected.t = VT_INT;
                    exp_bt = VT_INT;
                } else if (exp_bt == VT_SHORT) {
                    ty = "i32";
                    expected.t = VT_INT;
                    exp_bt = VT_INT;
                } else if (exp_bt == VT_INT) {
                    ty = "i32";
                } else {
                    ty = "i64";
                }
            }
            if (!strcmp(ty, "i8")) {
                char *cv = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i8", cv, iv);
                iv = cv;
            } else if (!strcmp(ty, "i16")) {
                char *cv = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i16", cv, iv);
                iv = cv;
            } else if (!strcmp(ty, "i32")) {
                char *cv = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i32", cv, iv);
                iv = cv;
            }
            argtypes[i] = ll_xstrdup(ty);
            argvals[i] = iv;
        }
        vpop();
    }

    /* Build function type */
    if (!unknown_proto)
        ftype_list = ll_build_call_ftype_list(fsym, has_sret);
    else
        ftype_list = ll_build_call_ftype_from_args(argtypes, nb_args,
                                                   has_sret);
    if (has_sret)
        ret_ll = ll_xstrdup("void");
    else if (small_ret_size)
        ret_ll = ll_xstrdup(ll_int_llvm_type(small_ret_size));
    else
        ret_ll = ll_xstrdup(ll_llvm_type(&ret_type));

    /* now vtop points at the function SValue */
    {
        SValue *fsv = vtop;
        direct = ((fsv->r & (VT_VALMASK | VT_LVAL)) == VT_CONST
                  && (fsv->r & VT_SYM) != 0
                  && fsv->sym != NULL);
        if (direct) {
            const char *name = ll_sym_elf_name(fsv->sym);
            if (!strncmp(name, "__atomic_", 9)) {
                char *aval = NULL;
                if (!ll_try_emit_atomic(name, argvals, argtypes, nb_args,
                                        &aval))
                    tcc_error("LLVM IR target: atomic operation '%s' is not supported", name);
                if (aval)
                    ll_emitf("store i64 %s, ptr %%vr0, align 8", aval);
                for (i = 0; i < nb_args; i++) {
                    tcc_free(argvals[i]);
                    tcc_free(argtypes[i]);
                }
                tcc_free(argvals);
                tcc_free(argtypes);
                tcc_free(params);
                tcc_free(ftype_list);
                tcc_free(ret_ll);
                vtop--;
                return;
            }
            callee = ll_global_ref(name);
            if (unknown_proto)
                ll_note_extern_decl(name, ret_ll, "...");
            else
                ll_note_extern_decl(name, ret_ll, ftype_list);
        } else {
            char *iv;
            gv(RC_INT);
            {
                int rr = vtop->r & VT_VALMASK;
                iv = ll_newtmp();
                ll_emitf("%s = load i64, ptr %%vr%d, align 8", iv, rr);
            }
            callee = ll_inttoptr(iv);
        }
    }

    ll_str_init(&callbuf);
    if (!strcmp(ret_ll, "void")) {
        ll_str_addf(&callbuf, "call %s (%s) %s(",
                    ret_ll, ftype_list, callee);
    } else {
        retname = ll_newtmp();
        ll_str_addf(&callbuf, "%s = call %s (%s) %s(",
                    retname, ret_ll, ftype_list, callee);
    }
    for (i = 0; i < nb_args; i++) {
        if (i)
            ll_str_add(&callbuf, ", ");
        ll_str_addf(&callbuf, "%s %s",
                    argtypes[i] ? argtypes[i] : "i64",
                    argvals[i] ? argvals[i] : "0");
    }
    ll_str_add(&callbuf, ")");
    ll_emit_str(callbuf.p, 0);
    ll_str_free(&callbuf);

    /* store return value into the return register */
    if (!has_sret && ret_bt != VT_VOID) {
        if (small_ret_size) {
            if (small_ret_size < 8) {
                char *iv = ll_newtmp();
                ll_emitf("%s = zext %s %s to i64", iv,
                         ll_int_llvm_type(small_ret_size), retname);
                ll_emitf("store i64 %s, ptr %%vr0, align 8", iv);
            } else {
                ll_emitf("store i64 %s, ptr %%vr0, align 8", retname);
            }
        } else if (ret_bt == VT_FLOAT || ret_bt == VT_DOUBLE) {
            char *dv = retname;
            if (ret_bt == VT_FLOAT) {
                dv = ll_newtmp();
                ll_emitf("%s = fpext float %s to double", dv, retname);
            }
            ll_emitf("store double %s, ptr %%vr6, align 8", dv);
        } else if (ret_bt == VT_PTR || ret_bt == VT_FUNC) {
            char *iv = ll_newtmp();
            ll_emitf("%s = ptrtoint ptr %s to i64", iv, retname);
            ll_emitf("store i64 %s, ptr %%vr0, align 8", iv);
        } else if (ret_bt == VT_LLONG) {
            ll_emitf("store i64 %s, ptr %%vr0, align 8", retname);
        } else if (ret_bt == VT_INT) {
            char *iv = ll_newtmp();
            ll_emitf("%s = zext i32 %s to i64", iv, retname);
            ll_emitf("store i64 %s, ptr %%vr0, align 8", iv);
        } else if (ret_bt == VT_SHORT) {
            char *iv = ll_newtmp();
            char *iv2 = ll_newtmp();
            if (ll_type_is_unsigned(ret_type.t))
                ll_emitf("%s = zext i16 %s to i32", iv, retname);
            else
                ll_emitf("%s = sext i16 %s to i32", iv, retname);
            ll_emitf("%s = zext i32 %s to i64", iv2, iv);
            ll_emitf("store i64 %s, ptr %%vr0, align 8", iv2);
        } else { /* byte/bool */
            char *iv = ll_newtmp();
            char *iv2 = ll_newtmp();
            if (ll_type_is_unsigned(ret_type.t))
                ll_emitf("%s = zext i8 %s to i32", iv, retname);
            else
                ll_emitf("%s = sext i8 %s to i32", iv, retname);
            ll_emitf("%s = zext i32 %s to i64", iv2, iv);
            ll_emitf("store i64 %s, ptr %%vr0, align 8", iv2);
        }
    }

    for (i = 0; i < nb_args; i++) {
        tcc_free(argvals[i]);
        tcc_free(argtypes[i]);
    }
    tcc_free(argvals);
    tcc_free(argtypes);
    tcc_free(params);
    tcc_free(callee);
    tcc_free(ftype_list);
    tcc_free(ret_ll);

    /* pop the function slot */
    vtop--;
}

/* ------------------------------------------------------------------------- */
/* arithmetic and conversions                                                */

static int ll_is_cmp_op(int op)
{
    return op == TOK_EQ || op == TOK_NE
        || op == TOK_LT || op == TOK_LE || op == TOK_GT || op == TOK_GE
        || op == TOK_ULT || op == TOK_ULE || op == TOK_UGT || op == TOK_UGE;
}

static const char *ll_icmp_pred(int op, int uns)
{
    switch (op) {
    case TOK_EQ: return "eq";
    case TOK_NE: return "ne";
    case TOK_LT: return uns ? "ult" : "slt";
    case TOK_LE: return uns ? "ule" : "sle";
    case TOK_GT: return uns ? "ugt" : "sgt";
    case TOK_GE: return uns ? "uge" : "sge";
    case TOK_ULT: return "ult";
    case TOK_ULE: return "ule";
    case TOK_UGT: return "ugt";
    case TOK_UGE: return "uge";
    default:
        tcc_error("LLVM IR target: unsupported comparison op 0x%x", op);
        return "eq";
    }
}

ST_FUNC void gen_opi(int op)
{
    int is64;
    int uns;
    int r1, r2;
    char *a, *b;

    is64 = ll_is64_type(vtop[-1].type.t);
    if (op != TOK_SHL && op != TOK_SHR && op != TOK_SAR)
        is64 = is64 || ll_is64_type(vtop->type.t);
    uns = ll_type_is_unsigned(vtop[-1].type.t);
    if (op == TOK_UDIV || op == TOK_UMOD || op == TOK_SHR
        || op == TOK_ULT || op == TOK_ULE || op == TOK_UGT || op == TOK_UGE)
        uns = 1;

    if (ll_is_cmp_op(op)) {
        if (!nocode_wanted) {
            gv2(RC_INT, RC_INT);
            r1 = vtop[-1].r & VT_VALMASK;
            r2 = vtop->r & VT_VALMASK;
            a = ll_newtmp();
            b = ll_newtmp();
            ll_emitf("%s = load i64, ptr %%vr%d, align 8", a, r1);
            ll_emitf("%s = load i64, ptr %%vr%d, align 8", b, r2);
            if (!is64) {
                char *a32 = ll_newtmp();
                char *b32 = ll_newtmp();
                char *c = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i32", a32, a);
                ll_emitf("%s = trunc i64 %s to i32", b32, b);
                ll_emitf("%s = icmp %s i32 %s, %s",
                         c, ll_icmp_pred(op, uns), a32, b32);
                ll_emitf("store i1 %s, ptr %%cmp_slot, align 1", c);
            } else {
                char *c = ll_newtmp();
                ll_emitf("%s = icmp %s i64 %s, %s",
                         c, ll_icmp_pred(op, uns), a, b);
                ll_emitf("store i1 %s, ptr %%cmp_slot, align 1", c);
            }
        } else {
            gv2(RC_INT, RC_INT);
        }
        ll_last_cmp_op = op;
        vtop--;
        vset_VT_CMP(op);
        return;
    }

    if (nocode_wanted) {
        gv2(RC_INT, RC_INT);
        vtop--;
        return;
    }

    gv2(RC_INT, RC_INT);
    r1 = vtop[-1].r & VT_VALMASK;
    r2 = vtop->r & VT_VALMASK;
    a = ll_newtmp();
    b = ll_newtmp();
    ll_emitf("%s = load i64, ptr %%vr%d, align 8", a, r1);
    ll_emitf("%s = load i64, ptr %%vr%d, align 8", b, r2);

    if (op == TOK_SHL || op == TOK_SHR || op == TOK_SAR) {
        if (is64) {
            char *cnt = ll_newtmp();
            char *res = ll_newtmp();
            const char *ins = op == TOK_SHL ? "shl"
                            : op == TOK_SHR ? "lshr" : "ashr";
            ll_emitf("%s = and i64 %s, 63", cnt, b);
            ll_emitf("%s = %s i64 %s, %s", res, ins, a, cnt);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res, r1);
        } else {
            char *a32 = ll_newtmp();
            char *b32 = ll_newtmp();
            char *cnt = ll_newtmp();
            char *res = ll_newtmp();
            char *res64 = ll_newtmp();
            const char *ins = op == TOK_SHL ? "shl"
                            : op == TOK_SHR ? "lshr" : "ashr";
            ll_emitf("%s = trunc i64 %s to i32", a32, a);
            ll_emitf("%s = trunc i64 %s to i32", b32, b);
            ll_emitf("%s = and i32 %s, 31", cnt, b32);
            ll_emitf("%s = %s i32 %s, %s", res, ins, a32, cnt);
            ll_emitf("%s = zext i32 %s to i64", res64, res);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res64, r1);
        }
    } else if (op == '/' || op == '%' || op == TOK_PDIV
               || op == TOK_UDIV || op == TOK_UMOD) {
        int is_unsigned = (op == TOK_UDIV || op == TOK_UMOD);
        int is_mod = (op == '%' || op == TOK_UMOD);
        const char *ins = is_mod
            ? (is_unsigned ? "urem" : "srem")
            : (is_unsigned ? "udiv" : "sdiv");
        if (is64) {
            char *res = ll_newtmp();
            ll_emitf("%s = %s i64 %s, %s", res, ins, a, b);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res, r1);
        } else {
            char *a32 = ll_newtmp();
            char *b32 = ll_newtmp();
            char *res = ll_newtmp();
            char *res64 = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i32", a32, a);
            ll_emitf("%s = trunc i64 %s to i32", b32, b);
            ll_emitf("%s = %s i32 %s, %s", res, ins, a32, b32);
            ll_emitf("%s = zext i32 %s to i64", res64, res);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res64, r1);
        }
    } else if (op == '+' || op == '-' || op == '*' || op == '&'
               || op == '|' || op == '^') {
        const char *ins = op == '+' ? "add" : op == '-' ? "sub"
                        : op == '*' ? "mul" : op == '&' ? "and"
                        : op == '|' ? "or" : "xor";
        if (is64) {
            char *res = ll_newtmp();
            ll_emitf("%s = %s i64 %s, %s", res, ins, a, b);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res, r1);
        } else {
            char *a32 = ll_newtmp();
            char *b32 = ll_newtmp();
            char *res = ll_newtmp();
            char *res64 = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i32", a32, a);
            ll_emitf("%s = trunc i64 %s to i32", b32, b);
            ll_emitf("%s = %s i32 %s, %s", res, ins, a32, b32);
            ll_emitf("%s = zext i32 %s to i64", res64, res);
            ll_emitf("store i64 %s, ptr %%vr%d, align 8", res64, r1);
        }
    } else {
        tcc_error("LLVM IR target: unsupported integer op 0x%x", op);
    }

    vtop--;
}

ST_FUNC void gen_opl(int op)
{
    gen_opi(op);
}

ST_FUNC void gen_va_start(void)
{
    char *addr;
    int base;
    if (nocode_wanted) {
        vtop -= 2;
        return;
    }
    /* Drop the 'last' expression; vtop now holds the va_list lvalue. */
    vtop--;
    base = vtop->r & VT_VALMASK;
    if (base == VT_LLOCAL)
        base = VT_LOCAL;
    if ((vtop->r & VT_LVAL) == 0 || base != VT_LOCAL)
        tcc_error("__builtin_va_start expects a local variable");
    addr = ll_addr(vtop);
    ll_emitf("call void @llvm.va_start.p0(ptr %s)", addr);
    ll_mod_used_va_start = 1;
    vtop--;
}

ST_FUNC void gen_opf(int op)
{
    int bt = vtop->type.t & VT_BTYPE;
    int r1, r2;
    char *a, *b, *res;

    if (bt == VT_LDOUBLE)
        tcc_error("LLVM IR target: long double is not supported yet");

    if (op == TOK_NEG) {
        if (!nocode_wanted) {
            gv(RC_FLOAT);
            r1 = vtop->r & VT_VALMASK;
            a = ll_newtmp();
            res = ll_newtmp();
            ll_emitf("%s = load double, ptr %%vr%d, align 8", a, r1);
            ll_emitf("%s = fneg double %s", res, a);
            if (bt == VT_FLOAT) {
                char *f = ll_newtmp();
                char *d = ll_newtmp();
                ll_emitf("%s = fptrunc double %s to float", f, res);
                ll_emitf("%s = fpext float %s to double", d, f);
                res = d;
            }
            ll_emitf("store double %s, ptr %%vr%d, align 8", res, r1);
            vtop->r = r1;
        } else {
            gv(RC_FLOAT);
        }
        return;
    }

    if (ll_is_cmp_op(op)) {
        const char *pred;
        int uns = 0;
        (void)uns;
        switch (op) {
        case TOK_EQ: pred = "oeq"; break;
        case TOK_NE: pred = "une"; break;
        case TOK_LT: case TOK_ULT: pred = "olt"; break;
        case TOK_LE: case TOK_ULE: pred = "ole"; break;
        case TOK_GT: case TOK_UGT: pred = "ogt"; break;
        case TOK_GE: case TOK_UGE: pred = "oge"; break;
        default: pred = "oeq"; break;
        }
        if (!nocode_wanted) {
            gv2(RC_FLOAT, RC_FLOAT);
            r1 = vtop[-1].r & VT_VALMASK;
            r2 = vtop->r & VT_VALMASK;
            a = ll_newtmp();
            b = ll_newtmp();
            res = ll_newtmp();
            ll_emitf("%s = load double, ptr %%vr%d, align 8", a, r1);
            ll_emitf("%s = load double, ptr %%vr%d, align 8", b, r2);
            ll_emitf("%s = fcmp %s double %s, %s", res, pred, a, b);
            ll_emitf("store i1 %s, ptr %%cmp_slot, align 1", res);
        } else {
            gv2(RC_FLOAT, RC_FLOAT);
        }
        ll_last_cmp_op = op;
        vtop--;
        vset_VT_CMP(op);
        return;
    }

    if (!nocode_wanted) {
        const char *ins;
        gv2(RC_FLOAT, RC_FLOAT);
        r1 = vtop[-1].r & VT_VALMASK;
        r2 = vtop->r & VT_VALMASK;
        a = ll_newtmp();
        b = ll_newtmp();
        res = ll_newtmp();
        ll_emitf("%s = load double, ptr %%vr%d, align 8", a, r1);
        ll_emitf("%s = load double, ptr %%vr%d, align 8", b, r2);
        switch (op) {
        case '+': ins = "fadd"; break;
        case '-': ins = "fsub"; break;
        case '*': ins = "fmul"; break;
        case '/': ins = "fdiv"; break;
        default:
            tcc_error("LLVM IR target: unsupported float op 0x%x", op);
            ins = "fadd";
            break;
        }
        ll_emitf("%s = %s double %s, %s", res, ins, a, b);
        if (bt == VT_FLOAT) {
            char *f = ll_newtmp();
            char *d = ll_newtmp();
            ll_emitf("%s = fptrunc double %s to float", f, res);
            ll_emitf("%s = fpext float %s to double", d, f);
            res = d;
        }
        ll_emitf("store double %s, ptr %%vr%d, align 8", res, r1);
        vtop--;
    } else {
        gv2(RC_FLOAT, RC_FLOAT);
        vtop--;
    }
}

ST_FUNC void gen_cvt_ftoi(int t)
{
    int src_bt = vtop->type.t & VT_BTYPE;
    char *d, *res;
    int r;

    if (src_bt == VT_LDOUBLE)
        tcc_error("LLVM IR target: long double is not supported yet");
    if (!nocode_wanted) {
        gv(RC_FLOAT);
        {
            int fr = vtop->r & VT_VALMASK;
            d = ll_newtmp();
            ll_emitf("%s = load double, ptr %%vr%d, align 8", d, fr);
        }
        res = ll_newtmp();
        if ((t & VT_BTYPE) == VT_LLONG) {
            if (t & VT_UNSIGNED)
                ll_emitf("%s = fptoui double %s to i64", res, d);
            else
                ll_emitf("%s = fptosi double %s to i64", res, d);
        } else {
            char *r32 = ll_newtmp();
            char *z = ll_newtmp();
            if (t & VT_UNSIGNED)
                ll_emitf("%s = fptoui double %s to i32", r32, d);
            else
                ll_emitf("%s = fptosi double %s to i32", r32, d);
            ll_emitf("%s = zext i32 %s to i64", z, r32);
            res = z;
        }
        r = get_reg(RC_INT);
        ll_emitf("store i64 %s, ptr %%vr%d, align 8", res, r);
        vtop->r = r;
    } else {
        gv(RC_FLOAT);
        r = get_reg(RC_INT);
        vtop->r = r;
    }
}

ST_FUNC void gen_cvt_itof(int t)
{
    int src_t = vtop->type.t;
    int dst_bt = t & VT_BTYPE;
    int uns = ll_type_is_unsigned(src_t);
    char *iv, *d, *res;
    int fr;

    if (dst_bt == VT_LDOUBLE)
        tcc_error("LLVM IR target: long double is not supported yet");
    if (!nocode_wanted) {
        gv(RC_INT);
        {
            int ir = vtop->r & VT_VALMASK;
            iv = ll_newtmp();
            ll_emitf("%s = load i64, ptr %%vr%d, align 8", iv, ir);
        }
        d = ll_newtmp();
        if (ll_is64_type(src_t)) {
            if (uns)
                ll_emitf("%s = uitofp i64 %s to double", d, iv);
            else
                ll_emitf("%s = sitofp i64 %s to double", d, iv);
        } else {
            char *i32 = ll_newtmp();
            ll_emitf("%s = trunc i64 %s to i32", i32, iv);
            if (uns)
                ll_emitf("%s = uitofp i32 %s to double", d, i32);
            else
                ll_emitf("%s = sitofp i32 %s to double", d, i32);
        }
        res = d;
        if (dst_bt == VT_FLOAT) {
            char *f = ll_newtmp();
            char *d2 = ll_newtmp();
            ll_emitf("%s = fptrunc double %s to float", f, res);
            ll_emitf("%s = fpext float %s to double", d2, f);
            res = d2;
        }
        fr = get_reg(RC_FLOAT);
        ll_emitf("store double %s, ptr %%vr%d, align 8", res, fr);
        vtop->r = fr;
    } else {
        gv(RC_INT);
        fr = get_reg(RC_FLOAT);
        vtop->r = fr;
    }
}

ST_FUNC void gen_cvt_ftof(int t)
{
    int bt = t & VT_BTYPE;
    if (bt == VT_LDOUBLE)
        tcc_error("LLVM IR target: long double is not supported yet");
    if (!nocode_wanted) {
        int r;
        char *d, *res;
        gv(RC_FLOAT);
        r = vtop->r & VT_VALMASK;
        d = ll_newtmp();
        ll_emitf("%s = load double, ptr %%vr%d, align 8", d, r);
        res = d;
        if (bt == VT_FLOAT) {
            char *f = ll_newtmp();
            char *d2 = ll_newtmp();
            ll_emitf("%s = fptrunc double %s to float", f, res);
            ll_emitf("%s = fpext float %s to double", d2, f);
            res = d2;
        }
        ll_emitf("store double %s, ptr %%vr%d, align 8", res, r);
        vtop->r = r;
    } else {
        gv(RC_FLOAT);
    }
}

ST_FUNC void gen_cvt_sxtw(void)
{
    if (!nocode_wanted) {
        int r;
        char *v, *t, *s;
        gv(RC_INT);
        r = vtop->r & VT_VALMASK;
        v = ll_newtmp();
        t = ll_newtmp();
        s = ll_newtmp();
        ll_emitf("%s = load i64, ptr %%vr%d, align 8", v, r);
        ll_emitf("%s = trunc i64 %s to i32", t, v);
        ll_emitf("%s = sext i32 %s to i64", s, t);
        ll_emitf("store i64 %s, ptr %%vr%d, align 8", s, r);
        vtop->r = r;
    } else {
        gv(RC_INT);
    }
}

ST_FUNC void gen_vla_sp_save(int addr)
{
    (void)addr;
    llvm_not_implemented("VLA");
}

ST_FUNC void gen_vla_sp_restore(int addr)
{
    (void)addr;
    llvm_not_implemented("VLA");
}

ST_FUNC void gen_vla_alloc(CType *type, int align)
{
    (void)type;
    (void)align;
    llvm_not_implemented("VLA");
}

ST_FUNC void gen_increment_tcov(SValue *sv)
{
    (void)sv;
    llvm_not_implemented("test coverage");
}

/* ------------------------------------------------------------------------- */
/* function epilog: serialize and store function IR                          */

typedef struct LLSplitLabel {
    int index;
    char *name;
} LLSplitLabel;

static int ll_cmp_split(const void *a, const void *b)
{
    const LLSplitLabel *x = a;
    const LLSplitLabel *y = b;
    if (x->index < y->index) return -1;
    if (x->index > y->index) return 1;
    return 0;
}

static void ll_print_inst(LLStr *out, LLInst *in)
{
    if (in->text) {
        ll_str_addf(out, "  %s\n", in->text);
    } else {
        LLBranch *br = &ll_branches[in->br_id];
        if (!br->target_label) {
            if (br->target_pos >= 0)
                br->target_label = ll_xstrdup(ll_label_for_pos(br->target_pos));
            else
                tcc_error("LLVM IR target: unresolved branch id=%d cond=%d pos=%d block=%d inst=%d",
                          in->br_id, br->cond, br->target_pos,
                          br->block, br->inst);
        }
        if (!br->cond) {
            ll_str_addf(out, "  br label %%%s\n", br->target_label);
        } else {
            ll_str_addf(out, "  br i1 %s, label %%%s, label %%bb%d\n",
                        br->cond_ssa ? br->cond_ssa : "false",
                        br->target_label, br->false_block);
        }
    }
}

static void ll_serialize_function(LLStr *out)
{
    int b;

    for (b = 0; b < ll_nblocks; b++) {
        LLBlock *blk = &ll_blocks[b];
        LLSplitLabel *splits = NULL;
        int nsplits = 0, capsplits = 0;
        int i, p = 0;
        int has_label;
        int first_segment = 1;
        int skip_empty = 0;

        if (blk->n == 0) {
            for (i = 0; i < ll_nlabels; i++) {
                if (ll_labels[i].block == b)
                    break;
            }
            if (i >= ll_nlabels && b == ll_nblocks - 1)
                skip_empty = 1;
        }
        if (skip_empty)
            continue;

        for (i = 0; i < ll_nlabels; i++) {
            if (ll_labels[i].block == b) {
                if (nsplits >= capsplits) {
                    capsplits = capsplits * 2 + 16;
                    splits = tcc_realloc(splits,
                                         capsplits * sizeof(LLSplitLabel));
                }
                splits[nsplits].index = ll_labels[i].index;
                splits[nsplits].name = ll_labels[i].label;
                nsplits++;
            }
        }
        if (nsplits > 1)
            qsort(splits, nsplits, sizeof(LLSplitLabel), ll_cmp_split);

        /* print base label */
        ll_str_addf(out, "bb%d:\n", b);
        has_label = 1;
        for (i = 0; i < nsplits; i++) {
            if (splits[i].index == 0)
                ll_str_addf(out, "%s:\n", splits[i].name);
        }

        p = 0;
        for (;;) {
            int next = blk->n;
            int next_label_idx = -1;
            int seg_last_term = 0;
            for (i = 0; i < nsplits; i++) {
                if (splits[i].index > p) {
                    next = splits[i].index;
                    next_label_idx = i;
                    break;
                }
            }
            if (next > blk->n)
                next = blk->n;
            for (i = p; i < next; i++) {
                ll_print_inst(out, &blk->inst[i]);
                if (blk->inst[i].is_term)
                    seg_last_term = 1;
                else
                    seg_last_term = 0;
            }
            if (next < blk->n) {
                if (!seg_last_term) {
                    ll_str_addf(out, "  br label %%%s\n",
                                splits[next_label_idx].name);
                }
                ll_str_addf(out, "%s:\n", splits[next_label_idx].name);
                for (i = next_label_idx + 1; i < nsplits; i++) {
                    if (splits[i].index == next)
                        ll_str_addf(out, "%s:\n", splits[i].name);
                }
                p = next;
                first_segment = 0;
                (void)first_segment;
                continue;
            }
            /* last segment */
            if (!seg_last_term) {
                if (blk->n == 0)
                    ll_str_add(out, "  unreachable\n");
                else
                    ll_str_add(out, "  unreachable\n");
            }
            break;
        }
        tcc_free(splits);
        (void)has_label;
    }
}

ST_FUNC void gfunc_epilog(void)
{
    int min_loc, baseoff, total, b;
    LLStr ftxt;
    char *ret_ll;
    char *param_defs;
    const char *name;
    const char *fn_ref;
    char *fn_ref_str;

    /* emit return */
    if (!nocode_wanted) {
        int ret_bt = ll_fn_ret.t & VT_BTYPE;
        if (ll_fn_struct_ret || ret_bt == VT_VOID) {
            ll_emit_termf("ret void");
        } else if (ret_bt == VT_STRUCT && ll_fn_small_ret_size) {
            char *v = ll_newtmp();
            ll_emitf("%s = load i64, ptr %%vr0, align 8", v);
            if (ll_fn_small_ret_size == 8) {
                ll_emit_termf("ret i64 %s", v);
            } else {
                char *t = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to %s", t, v,
                         ll_int_llvm_type(ll_fn_small_ret_size));
                ll_emit_termf("ret %s %s",
                              ll_int_llvm_type(ll_fn_small_ret_size), t);
            }
        } else if (ret_bt == VT_FLOAT || ret_bt == VT_DOUBLE) {
            char *d = ll_newtmp();
            ll_emitf("%s = load double, ptr %%vr6, align 8", d);
            if (ret_bt == VT_FLOAT) {
                char *f = ll_newtmp();
                ll_emitf("%s = fptrunc double %s to float", f, d);
                ll_emit_termf("ret float %s", f);
            } else {
                ll_emit_termf("ret double %s", d);
            }
        } else {
            char *v = ll_newtmp();
            ll_emitf("%s = load i64, ptr %%vr0, align 8", v);
            if (ret_bt == VT_PTR || ret_bt == VT_FUNC) {
                char *p = ll_inttoptr(v);
                ll_emit_termf("ret ptr %s", p);
            } else if (ret_bt == VT_BYTE || ret_bt == VT_BOOL) {
                char *t = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i8", t, v);
                ll_emit_termf("ret i8 %s", t);
            } else if (ret_bt == VT_SHORT) {
                char *t = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i16", t, v);
                ll_emit_termf("ret i16 %s", t);
            } else if (ret_bt == VT_INT) {
                char *t = ll_newtmp();
                ll_emitf("%s = trunc i64 %s to i32", t, v);
                ll_emit_termf("ret i32 %s", t);
            } else if (ret_bt == VT_LLONG) {
                ll_emit_termf("ret i64 %s", v);
            } else {
                tcc_error("LLVM IR target: unsupported return type");
            }
        }
    }

    min_loc = loc < 0 ? loc : 0;
    baseoff = -min_loc;
    total = (baseoff + 16 + 15) & ~15;

    if (ll_fn_struct_ret)
        ret_ll = ll_xstrdup("void");
    else if (ll_fn_small_ret_size)
        ret_ll = ll_xstrdup(ll_int_llvm_type(ll_fn_small_ret_size));
    else
        ret_ll = ll_xstrdup(ll_llvm_type(&ll_fn_ret));
    param_defs = ll_build_param_defs(&ll_fn_ret, ll_fn_sym->type.ref,
                                     ll_fn_struct_ret);
    name = ll_fn_name;
    fn_ref = ll_global_ref(name);
    fn_ref_str = ll_xstrdup(fn_ref);
    /* ll_global_ref allocates; fn_ref already copy; free original */
    tcc_free((void *)fn_ref);

    ll_str_init(&ftxt);
    ll_str_addf(&ftxt, "define %s%s %s(%s)",
                ll_fn_internal ? "internal " : "dso_local ",
                ret_ll, fn_ref_str, param_defs);
    if (ll_fn_dbg_id)
        ll_str_addf(&ftxt, " !dbg !%d", ll_fn_dbg_id);
    ll_str_add(&ftxt, " {\n");
    ll_str_add(&ftxt, "entry:\n");
    ll_str_addf(&ftxt, "  %%frame = alloca [%d x i8], align 16\n", total);
    ll_str_addf(&ftxt, "  %%frame_base = getelementptr i8, ptr %%frame, i64 %d\n",
                baseoff);
    for (b = 0; b < NB_REGS; b++) {
        if (reg_classes[b] & RC_FLOAT)
            ll_str_addf(&ftxt, "  %%vr%d = alloca double, align 8\n", b);
        else
            ll_str_addf(&ftxt, "  %%vr%d = alloca i64, align 8\n", b);
    }
    ll_str_add(&ftxt, "  %cmp_slot = alloca i1, align 1\n");
    ll_str_add(&ftxt, "  %vjmp_slot = alloca i64, align 8\n");
    ll_str_add(&ftxt, "  br label %bb0\n");
    ll_serialize_function(&ftxt);
    ll_str_add(&ftxt, "}\n");

    /* module output */
    {
        char *nm = ll_xstrdup(name);
        ll_add_func_out(nm, ftxt.p ? ftxt.p : "");
        tcc_free(nm);
    }

    tcc_free(ret_ll);
    tcc_free(param_defs);
    tcc_free(fn_ref_str);
    ll_str_free(&ftxt);
    ll_reset_function();
}

/* ------------------------------------------------------------------------- */
/* module output                                                             */

typedef struct LLRelocInfo {
    long long off;
    int symidx;
    long long addend;
    int type;
} LLRelocInfo;

static int ll_reloc_cmp(const void *a, const void *b)
{
    const LLRelocInfo *x = a;
    const LLRelocInfo *y = b;
    if (x->off < y->off) return -1;
    if (x->off > y->off) return 1;
    return 0;
}

/* build a constant pointer expression for a data relocation target */
static char *ll_sym_const_ptr(int symidx, long long addend,
                              TCCState *s1, int *out_is_func)
{
    ElfSym *es = &((ElfSym *)s1->symtab->data)[symidx];
    const char *name = ll_elf_sym_name_idx(s1, symidx);
    int shndx = es->st_shndx;
    char *base;
    long long off = addend;
    LLStr s;

    *out_is_func = 0;
    if (shndx == SHN_UNDEF) {
        if (ll_elf_is_func(es)) {
            *out_is_func = 1;
            ll_note_extern_funcname(name);
        } else {
            ll_note_extern_global(name);
        }
        base = ll_global_ref(name);
    } else if (shndx == SHN_COMMON) {
        base = ll_global_ref(name);
    } else if (shndx == SHN_ABS) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%lld",
                 (long long)((unsigned long long)es->st_value + addend));
        return ll_xfmt("inttoptr (i64 %s to ptr)", buf);
    } else if (shndx > 0 && shndx < s1->nb_sections) {
        Section *sec = s1->sections[shndx];
        if (sec && (sec == ll_text_section(s1)
                    || (sec->sh_flags & SHF_EXECINSTR))) {
            base = ll_global_ref(name);
        } else {
            base = ll_section_global(shndx);
            off += (long long)es->st_value;
        }
    } else {
        ll_note_extern_global(name);
        base = ll_global_ref(name);
    }
    if (off == 0)
        return base;
    ll_str_init(&s);
    ll_str_addf(&s, "getelementptr inbounds (i8, ptr %s, i64 %lld)",
                base, off);
    tcc_free(base);
    return s.p;
}

static void ll_print_byte_string(LLStr *out, const unsigned char *data, int len)
{
    int i;
    ll_str_addf(out, "[%d x i8] ", len);
    if (len == 0) {
        ll_str_add(out, "zeroinitializer");
        return;
    }
    {
        int all_zero = 1;
        for (i = 0; i < len; i++)
            if (data[i]) { all_zero = 0; break; }
        if (all_zero) {
            ll_str_add(out, "zeroinitializer");
            return;
        }
    }
    ll_str_add(out, "c\"");
    for (i = 0; i < len; i++)
        ll_str_addf(out, "\\%02X", data[i]);
    ll_str_add(out, "\"");
}

/* Emit thread_local globals for defined TLS symbols plus external decls. */
static void ll_emit_tls_globals(TCCState *s1, LLStr *out)
{
    int i, j, nsyms;
    nsyms = (int)(s1->symtab->data_offset / sizeof(ElfSym));
    for (i = 1; i < nsyms; i++) {
        ElfSym *es = &((ElfSym *)s1->symtab->data)[i];
        Section *sec;
        const char *sname;
        char *name, *ref;
        int stype = es->st_info & 0xf;
        int bind = es->st_info >> 4;
        int local;
        long long base_off, size;
        LLRelocInfo *rels = NULL;
        int nrel = 0, caprel = 0;
        int is_nobits;

        if (es->st_shndx <= 0 || es->st_shndx >= s1->nb_sections)
            continue;
        sec = s1->sections[es->st_shndx];
        if (!sec || !(sec->sh_flags & SHF_TLS))
            continue;
        if (stype == STT_SECTION || stype == STT_FILE)
            continue;
        sname = ll_elf_sym_name_idx(s1, i);
        if (!sname[0])
            continue;
        if (es->st_size == 0)
            continue;
        name = ll_tls_sym_name(s1, i);
        local = (bind == STB_LOCAL);
        base_off = (long long)es->st_value;
        size = (long long)es->st_size;
        is_nobits = (sec->sh_type == SHT_NOBITS);
        if (sec->reloc) {
            int n = (int)(sec->reloc->data_offset / sizeof(ElfW_Rel));
            for (j = 0; j < n; j++) {
                ElfW_Rel *rel = &((ElfW_Rel *)sec->reloc->data)[j];
                long long off = (long long)rel->r_offset;
                if (off >= base_off && off + 8 <= base_off + size) {
                    if (nrel >= caprel) {
                        caprel = caprel * 2 + 8;
                        rels = tcc_realloc(rels, caprel * sizeof(LLRelocInfo));
                    }
                    rels[nrel].off = off - base_off;
                    rels[nrel].symidx = (int)ELFW(R_SYM)(rel->r_info);
                    rels[nrel].type = (int)ELFW(R_TYPE)(rel->r_info);
                    rels[nrel].addend = (long long)rel->r_addend;
                    nrel++;
                }
            }
            if (nrel > 1)
                qsort(rels, nrel, sizeof(LLRelocInfo), ll_reloc_cmp);
        }
        ref = ll_global_ref(name);
        if (is_nobits || nrel == 0) {
            if (is_nobits) {
                ll_str_addf(out, "%s = %s thread_local global [%d x i8] zeroinitializer, align 16\n",
                            ref, local ? "internal" : "dso_local",
                            (int)size);
            } else {
                ll_str_addf(out, "%s = %s thread_local global ",
                            ref, local ? "internal" : "dso_local");
                ll_print_byte_string(out, sec->data + base_off, (int)size);
                ll_str_add(out, ", align 16\n");
            }
        } else {
            int cursor = 0, first = 1;
            LLStr typ, init;
            ll_str_init(&typ);
            ll_str_init(&init);
            for (j = 0; j < nrel; j++) {
                int off = (int)rels[j].off;
                if (off > cursor) {
                    if (!first) {
                        ll_str_add(&typ, ", ");
                        ll_str_add(&init, ", ");
                    }
                    ll_str_addf(&typ, "[%d x i8]", off - cursor);
                    ll_print_byte_string(&init, sec->data + base_off + cursor,
                                         off - cursor);
                    first = 0;
                }
                if (!first) {
                    ll_str_add(&typ, ", ");
                    ll_str_add(&init, ", ");
                }
                ll_str_add(&typ, "ptr");
                {
                    int is_func = 0;
                    char *cptr = ll_sym_const_ptr(rels[j].symidx,
                                                  rels[j].addend, s1,
                                                  &is_func);
                    ll_str_addf(&init, "ptr %s", cptr);
                    tcc_free(cptr);
                }
                first = 0;
                cursor = off + 8;
            }
            if (cursor < (int)size) {
                if (!first) {
                    ll_str_add(&typ, ", ");
                    ll_str_add(&init, ", ");
                }
                ll_str_addf(&typ, "[%d x i8]", (int)size - cursor);
                ll_print_byte_string(&init, sec->data + base_off + cursor,
                                     (int)size - cursor);
                first = 0;
            }
            if (first) {
                ll_str_add(&typ, "[0 x i8]");
                ll_str_add(&init, "zeroinitializer");
            }
            ll_str_addf(out, "%s = %s thread_local global <{ %s }> <{ %s }>, align 16\n",
                        ref, local ? "internal" : "dso_local", typ.p, init.p);
            ll_str_free(&typ);
            ll_str_free(&init);
        }
        tcc_free(ref);
        tcc_free(name);
        tcc_free(rels);
    }

    for (i = 0; i < ll_mod_nextern_tls; i++) {
        const char *name = ll_mod_extern_tls[i];
        int found = 0;
        for (j = 1; j < nsyms; j++) {
            ElfSym *es = &((ElfSym *)s1->symtab->data)[j];
            const char *sname = ll_elf_sym_name_idx(s1, j);
            if (!strcmp(sname, name) && es->st_shndx != SHN_UNDEF) {
                found = 1;
                break;
            }
        }
        if (!found) {
            char *ref = ll_global_ref(name);
            ll_str_addf(out, "%s = external thread_local global i8\n", ref);
            tcc_free(ref);
        }
    }
}

static void ll_emit_sections(TCCState *s1, LLStr *out)
{
    int sh;
    for (sh = 1; sh < s1->nb_sections; sh++) {
        Section *sec = s1->sections[sh];
        int nrel = 0;
        LLRelocInfo *rels = NULL;
        int i;
        int is_nobits;
        int size;

        if (!sec)
            continue;
        if (sec->sh_flags & 0x80000000) /* SHF_PRIVATE */
            continue;
        if (sec->sh_flags & SHF_TLS)
            continue;
        if (sec == ll_text_section(s1))
            continue;
        if (sec->sh_flags & SHF_EXECINSTR)
            continue;
        if (sec->sh_flags & 0x80000000) /* SHF_PRIVATE */
            continue;
        if (!(sec->sh_flags & SHF_ALLOC))
            continue;
        if (sec->data_offset == 0)
            continue;
        if (!strncmp(sec->name, ".rel", 4))
            continue;
        is_nobits = (sec->sh_type == SHT_NOBITS);
        size = (int)sec->data_offset;

        if (sec->reloc) {
            nrel = (int)(sec->reloc->data_offset / sizeof(ElfW_Rel));
            if (nrel > 0) {
                rels = tcc_malloc(nrel * sizeof(LLRelocInfo));
                for (i = 0; i < nrel; i++) {
                    ElfW_Rel *rel = &((ElfW_Rel *)sec->reloc->data)[i];
                    rels[i].off = (long long)rel->r_offset;
                    rels[i].symidx = (int)ELFW(R_SYM)(rel->r_info);
                    rels[i].type = (int)ELFW(R_TYPE)(rel->r_info);
                    rels[i].addend = (long long)rel->r_addend;
                }
                if (nrel > 1)
                    qsort(rels, nrel, sizeof(LLRelocInfo), ll_reloc_cmp);
            }
        }

        /* collect only relocations inside the section */
        {
            int nvalid = 0;
            for (i = 0; i < nrel; i++) {
                if (rels[i].off >= 0 && rels[i].off + 8 <= size)
                    rels[nvalid++] = rels[i];
            }
            nrel = nvalid;
        }

        if (is_nobits || nrel == 0) {
            if (is_nobits) {
                ll_str_addf(out, "@__ccap_s%d = internal global [%d x i8] zeroinitializer, align 16\n",
                            sh, size);
            } else {
                ll_str_addf(out, "@__ccap_s%d = internal global ", sh);
                ll_print_byte_string(out, sec->data, size);
                ll_str_add(out, ", align 16\n");
            }
        } else {
            /* packed struct with pointer fields at relocation offsets */
            int cursor = 0;
            LLStr typ, init;
            int first = 1;
            ll_str_init(&typ);
            ll_str_init(&init);
            for (i = 0; i < nrel; i++) {
                int off = (int)rels[i].off;
                if (off > cursor) {
                    if (!first) {
                        ll_str_add(&typ, ", ");
                        ll_str_add(&init, ", ");
                    }
                    ll_str_addf(&typ, "[%d x i8]", off - cursor);
                    ll_print_byte_string(&init, sec->data + cursor,
                                         off - cursor);
                    first = 0;
                }
                if (!first) {
                    ll_str_add(&typ, ", ");
                    ll_str_add(&init, ", ");
                }
                ll_str_add(&typ, "ptr");
                {
                    int is_func = 0;
                    char *cptr;
                    cptr = ll_sym_const_ptr(rels[i].symidx,
                                                  rels[i].addend, s1,
                                                  &is_func);
                    ll_str_addf(&init, "ptr %s", cptr);
                    tcc_free(cptr);
                }
                first = 0;
                cursor = off + 8;
            }
            if (cursor < size) {
                if (!first) {
                    ll_str_add(&typ, ", ");
                    ll_str_add(&init, ", ");
                }
                ll_str_addf(&typ, "[%d x i8]", size - cursor);
                ll_print_byte_string(&init, sec->data + cursor, size - cursor);
                first = 0;
            }
            if (first) {
                ll_str_add(&typ, "[0 x i8]");
                ll_str_add(&init, "zeroinitializer");
            }
            ll_str_addf(out, "@__ccap_s%d = internal global <{ %s }> <{ %s }>, align 16\n",
                        sh, typ.p, init.p);
            ll_str_free(&typ);
            ll_str_free(&init);
        }
        tcc_free(rels);
    }
}

static int ll_exportable_sym_name(const char *name)
{
    if (!name || !name[0])
        return 0;
    if (name[0] == '<' || name[0] == '.' || name[0] == '$')
        return 0;
    if (name[0] == 'L' && name[1] == '.')
        return 0;
    return 1;
}

static void ll_emit_common_and_aliases(TCCState *s1, LLStr *out)
{
    int i, nsyms;
    nsyms = (int)(s1->symtab->data_offset / sizeof(ElfSym));

    /* common symbols */
    for (i = 1; i < nsyms; i++) {
        ElfSym *es = &((ElfSym *)s1->symtab->data)[i];
        const char *name;
        int align, local;
        if (es->st_shndx != SHN_COMMON)
            continue;
        name = ll_elf_sym_name_idx(s1, i);
        align = (int)es->st_value;
        if (align < 1)
            align = 1;
        local = ((es->st_info >> 4) == STB_LOCAL);
        if (!ll_exportable_sym_name(name))
            continue;
        {
            char *ref = ll_global_ref(name);
            ll_str_addf(out, "%s = %s%s [%d x i8] zeroinitializer, align %d\n",
                        ref, local ? "internal " : "common ",
                        local ? "global" : "global",
                        (int)es->st_size, align);
            tcc_free(ref);
        }
    }

    /* Exported data symbols: alias the named symbol into the section data. */
    for (i = 1; i < nsyms; i++) {
        ElfSym *es = &((ElfSym *)s1->symtab->data)[i];
        const char *name;
        int bind = es->st_info >> 4;
        int stype = es->st_info & 0xf;
        int shndx = es->st_shndx;
        Section *sec;
        char *ref, *sbase;
        if (bind == STB_LOCAL)
            continue;
        if (stype != STT_OBJECT && stype != STT_NOTYPE)
            continue;
        if (shndx == SHN_UNDEF || shndx == SHN_COMMON || shndx == SHN_ABS)
            continue;
        if (shndx <= 0 || shndx >= s1->nb_sections)
            continue;
        sec = s1->sections[shndx];
        if (!sec || sec == ll_text_section(s1)
            || (sec->sh_flags & SHF_EXECINSTR)
            || (sec->sh_flags & SHF_TLS)
            || (sec->sh_flags & 0x80000000)
            || !(sec->sh_flags & SHF_ALLOC)
            || sec->data_offset == 0)
            continue;
        name = ll_elf_sym_name_idx(s1, i);
        if (!ll_exportable_sym_name(name))
            continue;
        ref = ll_global_ref(name);
        sbase = ll_section_global(shndx);
        if (es->st_value == 0) {
            ll_str_addf(out, "%s = alias i8, ptr %s\n", ref, sbase);
        } else {
            ll_str_addf(out, "%s = alias i8, ptr getelementptr inbounds (i8, ptr %s, i64 %lld)\n",
                        ref, sbase, (long long)es->st_value);
        }
        tcc_free(ref);
        tcc_free(sbase);
    }

    /* external data declarations for unresolved references */
    for (i = 0; i < ll_mod_nextern_globals; i++) {
        const char *name = ll_mod_extern_globals[i];
        int j;
        int found = 0;
        for (j = 1; j < nsyms; j++) {
            ElfSym *es = &((ElfSym *)s1->symtab->data)[j];
            const char *sname = ll_elf_sym_name_idx(s1, j);
            if (strcmp(sname, name))
                continue;
            if (es->st_shndx != SHN_UNDEF) {
                found = 1;
                break;
            }
        }
        if (!found) {
            char *ref = ll_global_ref(name);
            ll_str_addf(out, "%s = external global i8\n", ref);
            tcc_free(ref);
        }
    }
}

static int ll_name_defined_func(const char *name)
{
    int i;
    for (i = 0; i < ll_mod_nfuncs; i++)
        if (!strcmp(ll_mod_funcs[i].name, name))
            return 1;
    return 0;
}

static void ll_emit_decls(TCCState *s1, LLStr *out)
{
    int i;
    for (i = 0; i < ll_mod_ndecls; i++) {
        LLExternDecl *d = &ll_mod_decls[i];
        char *ref;
        if (ll_name_defined_func(d->name))
            continue;
        ref = ll_global_ref(d->name);
        ll_str_addf(out, "declare %s %s(%s)\n", d->ret, ref, d->params);
        tcc_free(ref);
    }
    for (i = 0; i < ll_mod_nextern_funcnames; i++) {
        const char *name = ll_mod_extern_funcnames[i];
        int j;
        int has_decl = 0;
        if (ll_name_defined_func(name))
            continue;
        for (j = 0; j < ll_mod_ndecls; j++) {
            if (!strcmp(ll_mod_decls[j].name, name)) {
                has_decl = 1;
                break;
            }
        }
        if (has_decl)
            continue;
        {
            char *ref = ll_global_ref(name);
            ll_str_addf(out, "declare void %s()\n", ref);
            tcc_free(ref);
        }
    }
}

static int ll_output_error(TCCState *s1, const char *msg)
{
    tcc_enter_state(s1);
    tcc_error_noabort("%s", msg);
    return -1;
}

ST_FUNC int tcc_output_llvm(TCCState *s1, const char *filename)
{
    FILE *fp;
    LLStr out;
    int i, sh;

    ll_module_ensure(s1);

    if (s1->do_omni)
        return ll_output_error(s1, "LLVM IR target: omni debugger is not supported yet");
    if (s1->do_debug)
        ll_dbg_enabled = 1;
    (void)sh;

    ll_str_init(&out);
    ll_str_add(&out, "; ModuleID = 'ccap'\n");
#if defined(_WIN32)
    ll_str_add(&out, "target triple = \"x86_64-w64-windows-gnu\"\n\n");
#else
    ll_str_add(&out, "target triple = \"x86_64-pc-linux-gnu\"\n\n");
#endif

    if (ll_mod_used_memcpy)
        ll_str_add(&out,
            "declare void @llvm.memmove.p0.p0.i64(ptr, ptr, i64, i1)\n");
    if (ll_mod_used_va_start)
        ll_str_add(&out, "declare void @llvm.va_start.p0(ptr)\n");
    if (ll_mod_used_tls)
        ll_str_add(&out, "declare ptr @llvm.threadlocal.address.p0(ptr)\n");

    if (ll_dbg_enabled) {
        int fid = ll_dbg_cur_file_id ? ll_dbg_cur_file_id
                                     : ll_dbg_get_file("<unknown>");
        ll_dbg_ensure_cu(fid);
        ll_str_addf(&out, "!llvm.dbg.cu = !{!%d}\n", ll_dbg_cu_id);
        ll_str_addf(&out, "!llvm.module.flags = !{!%d, !%d}\n\n",
                    ll_dbg_flag_ver_id, ll_dbg_flag_wchar_id);
    }

    ll_emit_common_and_aliases(s1, &out);
    ll_emit_sections(s1, &out);
    ll_emit_tls_globals(s1, &out);

    for (i = 0; i < ll_mod_nfuncs; i++) {
        ll_str_add(&out, "\n");
        ll_str_add(&out, ll_mod_funcs[i].text);
        ll_str_add(&out, "\n");
    }
    ll_emit_decls(s1, &out);

    if (ll_dbg_enabled && ll_dbg_nodes.p) {
        ll_str_add(&out, "\n");
        ll_str_add(&out, ll_dbg_nodes.p);
    }

    fp = fopen(filename, "wb");
    if (!fp) {
        ll_str_free(&out);
        return ll_output_error(s1, "could not write output LLVM IR file");
    }
    fwrite(out.p, 1, out.len, fp);
    fclose(fp);
    ll_str_free(&out);

    ll_module_reset(NULL);
    return 0;
}

#endif /* TARGET_DEFS_ONLY */












