/*
 *  module  : symbol.c
 *  version : 1.8
 *  date    : 09/16/24
 */
#include "globals.h"
#include <stdarg.h>

static void stderr_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int needed = vsnprintf(NULL, 0, fmt, ap_copy);
    va_end(ap_copy);
    if (needed >= 0) {
        size_t size = (size_t)needed + 1;
        char *buffer = malloc(size);
        if (buffer) {
            vsnprintf(buffer, size, fmt, ap);
            fwrite(buffer, 1, size - 1, stderr);
            free(buffer);
        }
    }
    va_end(ap);
}

/*
 * enterglobal stores an unknown global identifier in the symbol table.
 */
static int enterglobal(pEnv env, char* name)
{
    Entry ent;
    int index;

    PARALLEL_UNSAFE(env);
    index = vec_size(env->symtab);
    memset(&ent, 0, sizeof(ent)); /* make sure that all fields are 0 */
    ent.name = strdup(name);      /* copy to permanent memory */
    ent.is_user = 1;
    ent.flags = env->config.inlining ? IMMEDIATE : OK;
    ent.u.body = 0;             /* may be assigned in definition */
    addsymbol(env, ent, index); /* add symbol entry to hash table */
    vec_push(env->symtab, ent);
    return index;
}

/*
 * Lookup first searches name in the local symbol tables, if not found in the
 * global symbol table, if still not found enters name in the global table.
 */
int lookup(pEnv env, char* name)
{
    int index;

    /*
     * Sequential search in the local tables is replaced by a search in the
     * hash table, where each entry receives a unique key built from module +
     * name, or section number + name, separated by a full stop. The hash table
     * thus contains local symbols, but each local section has its own numeric
     * identifier. Local symbols are only accessable from their accompanying
     * public sections. In case a qualified symbol cannot be found, it is
     * entered as classified symbol in the symbol table. Global symbols are not
     * added during the first time read of private sections.
     */
    if ((index = qualify(env, name)) == 0)
        /* not found, enter in global, unless it is a module-member */
        if (strchr(name, '.') == 0)
            index = enterglobal(env, name);
    return index;
}

/*
 * Enteratom enters a symbol in the symbol table, maybe a local symbol. This
 * local symbol is also added to the hash table, but in its classified form.
 */
int enteratom(pEnv env, char* name)
{
    int index;

    /*
     * Local symbols are only added during the first read of private sections
     * and public sections of a module.
     * They should be found during the second read.
     */
    if ((index = qualify(env, name)) == 0)
        index = enterglobal(env, classify(env, name));
    return index;
}

/*
 * definition reads a definition. The right side is processed first. This makes
 * redefinition of "true" and "false" possible.
 */
static int definition(pEnv env, int ch)
{
    int index;
    Entry ent;
    char* name;

    if (env->scanner.sym == LIBRA || env->scanner.sym == PRIVATE || env->scanner.sym == HIDE
        || env->scanner.sym == MODULE_ || env->scanner.sym == CONST_) {
        ch = compound_def(env, ch);
        if (env->scanner.sym == '.')
            ch = getsym(env, ch);
        else
            error(env, "END or period '.' expected in compound definition");
        return ch;
    }

    if (env->scanner.sym != USR_)
        /*   NOW ALLOW EMPTY DEFINITION:
              { error(env, "atom expected at start of definition");
            abortexecution_(env, ABORT_RETRY); }
        */
        return ch;

    /* sym == USR_ : */
    name = GC_CTX_STRDUP(env, env->str);

    ch = getsym(env, ch);
    if (env->scanner.sym == EQDEF)
        ch = getsym(env, ch);
    else
        error(env, "== expected in definition");
    ch = readterm(env, ch);

    index = enteratom(env, name);
    ent = vec_at(env->symtab, index);
    if (!ent.is_user && env->config.overwrite) {
        fflush(stdout);
        stderr_printf("warning: overwriting inbuilt '%s'\n", ent.name);
    }
    ent.is_user = 1;
    ent.u.body = nodevalue(env->stck).lis;
    vec_at(env->symtab, index) = ent;
#ifdef JOY_SESSION
    /* Write-through to persistent session if active */
    if (env->session && env->session->persistent) {
        session_persist_symbol(env, name, ent.u.body);
    }
#endif
    env->stck = nextnode1(env->stck);
    return ch;
}

/*
 * defsequence reads a definition sequence. The definitions are stored in the
 * symbol table.
 */
static int defsequence(pEnv env, int ch)
{
    if (env->scanner.sym == CONST_)
        env->config.inlining = 1;
    do {
        ch = getsym(env, ch);
        ch = definition(env, ch);
    } while (env->scanner.sym == ';');
    env->config.inlining = 0;
    return ch;
}

/*
 * Handle a compound definition.
 */
int compound_def(pEnv env, int ch)
{
    switch (env->scanner.sym) {
    case MODULE_:
        ch = getsym(env, ch);
        if (env->scanner.sym != USR_)
            abortexecution_(env, ABORT_RETRY);
        initmod(env, env->str); /* initmod adds name to the module */
        ch = getsym(env, ch);
        ch = compound_def(env, ch);
        exitmod(); /* exitmod deregisters a module */
        break;

    case PRIVATE:
    case HIDE:
        initpriv(env); /* initpriv increases the hide number */
        ch = defsequence(env, ch);
        stoppriv(); /* stoppriv changes private to public */
        ch = compound_def(env, ch);
        exitpriv(); /* exitpriv lowers the hide stack */
        break;

    case PUBLIC:
    case LIBRA:
    case IN__:
    case CONST_:
        ch = defsequence(env, ch);
        break;

    default:
        fflush(stdout);
        stderr_printf("warning: empty compound definition\n");
        break;
    }
    return ch;
}

/*
 * Lexical bindings for let, match and cases: the body is copied with each
 * bound name replaced by its value. Names that an inner literal let, match
 * or cases rebinds are shadowed in that inner body. The symbol table is not
 * written, so bindings never reach called definitions.
 */
void let_(pEnv env);
void match_(pEnv env);
void cases_(pEnv env);

/* Bound names and values; build 0 only counts nodes */
typedef struct Subst {
    const int* syms;
    const Index* vals;
    unsigned char* masks; /* one active-name mask per nesting level */
    int n, build, cells;
} Subst;

/* Nodes newnode2 allocates for a copy of p */
static int node_cells(pEnv env, Index p)
{
    int size;

    if (nodetype(p) != STRING_ && nodetype(p) != BIGNUM_)
        return 1;
    size = env->memory[p].len + 1 - (int)sizeof(Types);
    return size > 0 ? 1 + (size + (int)sizeof(Node) - 1) / (int)sizeof(Node) : 1;
}

/* Deepest list nesting below p */
static int list_depth(pEnv env, Index p)
{
    int d, max = 0;

    for (; p; p = nextnode1(p))
        if (nodetype(p) == LIST_ && (d = 1 + list_depth(env, nodevalue(p).lis)) > max)
            max = d;
    return max;
}

/* p starts a literal [binders] [body] let or [pattern] [action] match */
static int is_pair_binder(pEnv env, Index p)
{
    Index q;

    if (nodetype(p) != LIST_ || !(q = nextnode1(p)) || nodetype(q) != LIST_)
        return 0;
    q = nextnode1(q);
    return q && nodetype(q) == ANON_FUNCT_
        && (nodevalue(q).proc == let_ || nodevalue(q).proc == match_);
}

/* p starts a literal [[[pattern] [action]] ...] cases */
static int is_cases_binder(pEnv env, Index p)
{
    Index q;

    if (nodetype(p) != LIST_ || !(q = nextnode1(p)))
        return 0;
    return nodetype(q) == ANON_FUNCT_ && nodevalue(q).proc == cases_;
}

/* p is a [pattern] [action] ... case */
static int is_case(pEnv env, Index p)
{
    return p && nodetype(p) == LIST_ && nextnode1(p) && nodetype(nextnode1(p)) == LIST_;
}

static int any_active(const Subst* s, const unsigned char* act)
{
    int i;

    for (i = 0; i < s->n; i++)
        if (act[i])
            return 1;
    return 0;
}

/* The value bound to p, or 0; duplicate names resolve to the first */
static Index bound_value(pEnv env, const Subst* s, const unsigned char* act, Index p)
{
    int i;

    if (nodetype(p) != USR_)
        return 0;
    for (i = 0; i < s->n; i++)
        if (act[i] && s->syms[i] == nodevalue(p).ent)
            return s->vals[i];
    return 0;
}

/* Switch off in m every name that occurs in binders, nested lists included */
static void shadow(pEnv env, const Subst* s, unsigned char* m, Index binders)
{
    int i;

    for (; binders; binders = nextnode1(binders))
        if (nodetype(binders) == LIST_)
            shadow(env, s, m, nodevalue(binders).lis);
        else if (nodetype(binders) == USR_)
            for (i = 0; i < s->n; i++)
                if (s->syms[i] == nodevalue(binders).ent)
                    m[i] = 0;
}

/* The mask for a body nested at level, with binders shadowed */
static unsigned char* inner_mask(pEnv env, const Subst* s, const unsigned char* act,
                                 int level, Index binders)
{
    unsigned char* m = s->masks + (size_t)(level + 1) * s->n;

    memcpy(m, act, s->n);
    shadow(env, s, m, binders);
    return m;
}

/* Append a copy of src, or a list node holding lis */
static void emit(pEnv env, Subst* s, Index* head, Index* tail, Index src, int is_list,
                 Index lis)
{
    Index q;

    if (!s->build) {
        s->cells += is_list ? 1 : node_cells(env, src);
        return;
    }
    q = is_list ? LIST_NEWNODE(lis, 0) : newnode2(env, src, 0);
    if (*tail)
        env->memory[*tail].next = q;
    else
        *head = q;
    *tail = q;
}

static Index subst(pEnv env, Index p, Subst* s, const unsigned char* act, int level);

/* Copy a cases list: in each case, the pattern shadows the action */
static Index subst_cases(pEnv env, Index p, Subst* s, const unsigned char* act, int level)
{
    Index head = 0, tail = 0, chead, ctail, c, q;

    if (!any_active(s, act))
        return s->build ? p : 0;
    for (; p; p = nextnode1(p)) {
        if (nodetype(p) != LIST_ || !is_case(env, c = nodevalue(p).lis)) {
            q = nodetype(p) == LIST_ ? subst(env, nodevalue(p).lis, s, act, level + 1) : 0;
            emit(env, s, &head, &tail, p, nodetype(p) == LIST_, q);
            continue;
        }
        chead = ctail = 0;
        emit(env, s, &chead, &ctail, 0, 1, nodevalue(c).lis);
        q = subst(env, nodevalue(nextnode1(c)).lis, s,
                  inner_mask(env, s, act, level + 1, nodevalue(c).lis), level + 2);
        emit(env, s, &chead, &ctail, 0, 1, q);
        q = subst(env, nextnode1(nextnode1(c)), s, act, level + 1);
        if (s->build && ctail)
            env->memory[ctail].next = q;
        emit(env, s, &head, &tail, 0, 1, chead);
    }
    return head;
}

/*
 * Copy list p with active bound names replaced by their values. Sublists
 * without active names are shared. The caller reserves the counted nodes,
 * so no GC moves an index held here.
 */
static Index subst(pEnv env, Index p, Subst* s, const unsigned char* act, int level)
{
    Index head = 0, tail = 0, v, q;

    if (!any_active(s, act))
        return s->build ? p : 0;
    for (; p; p = nextnode1(p)) {
        if (is_pair_binder(env, p)) {
            emit(env, s, &head, &tail, 0, 1, nodevalue(p).lis);
            q = nodevalue(p).lis;
            p = nextnode1(p);
            q = subst(env, nodevalue(p).lis, s, inner_mask(env, s, act, level, q), level + 1);
            emit(env, s, &head, &tail, 0, 1, q);
        } else if (is_cases_binder(env, p)) {
            q = subst_cases(env, nodevalue(p).lis, s, act, level);
            emit(env, s, &head, &tail, 0, 1, q);
        } else if ((v = bound_value(env, s, act, p)) != 0)
            emit(env, s, &head, &tail, v, 0, 0);
        else if (nodetype(p) == LIST_) {
            q = subst(env, nodevalue(p).lis, s, act, level + 1);
            emit(env, s, &head, &tail, 0, 1, q);
        } else
            emit(env, s, &head, &tail, p, 0, 0);
    }
    return head;
}

/* Fill vals from the stack; return the node below the values */
static Index read_values(pEnv env, Index* vals, int n, int gap)
{
    Index cur = nextnode1(env->stck);
    int i;

    for (i = 0; i < gap; i++)
        cur = nextnode1(cur);
    for (i = n - 1; i >= 0; i--, cur = nextnode1(cur))
        vals[i] = cur;
    return cur;
}

/*
 * The stack holds a list node with the body, gap other nodes, then n values;
 * the top value binds syms[n-1]. Pop them all and execute the body with the
 * names replaced by the values. Takes ownership of the malloc'd syms.
 */
void exec_substituted(pEnv env, int* syms, int n, int gap)
{
    Subst s;
    Index* vals;
    Index below, body;
    int depth;

    depth = list_depth(env, nodevalue(env->stck).lis);
    vals = malloc(n * sizeof(Index));
    s.masks = malloc((size_t)(depth + 2) * n);
    if (!vals || !s.masks) {
        free(syms);
        free(vals);
        free(s.masks);
        execerror(env, "memory", "bindings");
    }
    memset(s.masks, 1, n);
    s.syms = syms;
    s.vals = vals;
    s.n = n;

    /* Count, reserve, then re-read the indices: the reservation may GC */
    read_values(env, vals, n, gap);
    s.build = s.cells = 0;
    subst(env, nodevalue(env->stck).lis, &s, s.masks, 0);
    ensure_capacity(env, s.cells);
    below = read_values(env, vals, n, gap);
    s.build = 1;
    body = subst(env, nodevalue(env->stck).lis, &s, s.masks, 0);
    env->stck = below;
    free(syms);
    free(vals);
    free(s.masks);
    exec_term(env, body);
}
