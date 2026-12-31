#include "aethran.h"
#include "sim_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AETHRAN_MAX_TOKENS 128
#define AETHRAN_MAX_NODES  128
#define AETHRAN_MAX_DEPTH  32

typedef enum TokenKind {
    TOK_END, TOK_IDENT, TOK_NUMBER, TOK_SET, TOK_WHEN,
    TOK_DOT, TOK_ASSIGN, TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH,
    TOK_CARET, TOK_LT, TOK_LE, TOK_GT, TOK_GE, TOK_EQ, TOK_AND, TOK_OR, TOK_NOT,
    TOK_ARROW, TOK_LPAREN, TOK_RPAREN, TOK_LBRACE, TOK_RBRACE,
    TOK_FORMULA_START, TOK_FORMULA_END, TOK_AETH, TOK_VRA, TOK_KAEL, TOK_VAER, TOK_APOSTROPHE,
} TokenKind;

typedef struct Token { TokenKind kind; i32 number; u32 offset; char text[32]; } Token;

typedef enum NodeKind { NODE_NUMBER, NODE_PROPERTY, NODE_BINARY, NODE_COMPARE, NODE_SET, NODE_SPELL, NODE_GUARD } NodeKind;
typedef enum Property { PROP_HEALTH, PROP_MAX_HEALTH, PROP_GOLD } Property;
typedef enum Binary { BIN_ADD, BIN_SUB, BIN_MUL, BIN_DIV, BIN_POW } Binary;
typedef enum Compare { CMP_LT, CMP_LE, CMP_GT, CMP_GE, CMP_EQ, CMP_AND, CMP_OR } Compare;

typedef struct Node {
    NodeKind kind;
    u32 depth;
    union {
        i32 number;
        Property property;
        struct { u8 op; u16 left, right; } binary;
        struct { u8 op; u16 left, right; } compare;
        struct { Property property; u16 value; } set;
        u8 spell_shape;
        struct { u16 condition, action; } guard;
    } as;
} Node;

struct AethranProgram {
    Node nodes[AETHRAN_MAX_NODES]; u16 count, root; u32 cost, depth;
    u8 forced_damage_type, ring_outer, ring_middle, ring_inner;
};

typedef struct Parser { const char *source; Token tokens[AETHRAN_MAX_TOKENS]; u32 count, at; AethranProgram *program; AethranError *error; } Parser;

static void fail(Parser *p, AethranStatus status, u32 offset, const char *message)
{
    if (p->error && p->error->status == AETHRAN_OK) {
        p->error->status = status; p->error->offset = offset;
        snprintf(p->error->message, sizeof p->error->message, "%s", message);
    }
}

static bool push_token(Parser *p, Token t)
{
    if (p->count >= AETHRAN_MAX_TOKENS) { fail(p, AETHRAN_ERR_LIMIT, t.offset, "token limit exceeded"); return false; }
    p->tokens[p->count++] = t; return true;
}

static bool lex(Parser *p)
{
    const char *s = p->source; u32 i = 0;
    while (s[i]) {
        if (isspace((unsigned char)s[i])) { ++i; continue; }
        Token t = { 0 }; t.offset = i;
        if (strncmp(s + i, "⟐", strlen("⟐")) == 0) { i += (u32)strlen("⟐"); t.kind = TOK_FORMULA_START; }
        else if (strncmp(s + i, "◇", strlen("◇")) == 0) { i += (u32)strlen("◇"); t.kind = TOK_AETH; }
        else if (strncmp(s + i, "⟡", strlen("⟡")) == 0) { i += (u32)strlen("⟡"); t.kind = TOK_FORMULA_END; }
        else if (strncmp(s + i, "△", strlen("△")) == 0) { i += (u32)strlen("△"); t.kind = TOK_VRA; }
        else if (strncmp(s + i, "⌑", strlen("⌑")) == 0) { i += (u32)strlen("⌑"); t.kind = TOK_KAEL; }
        else if (strncmp(s + i, "✧", strlen("✧")) == 0) { i += (u32)strlen("✧"); t.kind = TOK_VAER; }
        else if (strncmp(s + i, "⇒", strlen("⇒")) == 0) { i += (u32)strlen("⇒"); t.kind = TOK_ARROW; }
        else if (strncmp(s + i, "⇔", strlen("⇔")) == 0) { i += (u32)strlen("⇔"); t.kind = TOK_EQ; }
        else if (strncmp(s + i, "≤", strlen("≤")) == 0) { i += (u32)strlen("≤"); t.kind = TOK_LE; }
        else if (strncmp(s + i, "≥", strlen("≥")) == 0) { i += (u32)strlen("≥"); t.kind = TOK_GE; }
        else if (strncmp(s + i, "×", strlen("×")) == 0) { i += (u32)strlen("×"); t.kind = TOK_STAR; }
        else if (strncmp(s + i, "−", strlen("−")) == 0) { i += (u32)strlen("−"); t.kind = TOK_MINUS; }
        else if (strncmp(s + i, "∧", strlen("∧")) == 0) { i += (u32)strlen("∧"); t.kind = TOK_AND; }
        else if (strncmp(s + i, "∨", strlen("∨")) == 0) { i += (u32)strlen("∨"); t.kind = TOK_OR; }
        else if (strncmp(s + i, "¬", strlen("¬")) == 0) { i += (u32)strlen("¬"); t.kind = TOK_NOT; }
        else if (isalpha((unsigned char)s[i]) || s[i] == '_') {
            u32 begin = i++; while (isalnum((unsigned char)s[i]) || s[i] == '_') ++i;
            u32 n = i - begin; if (n >= sizeof t.text) n = sizeof t.text - 1;
            memcpy(t.text, s + begin, n); t.text[n] = 0;
            t.kind = strcmp(t.text, "set") == 0 ? TOK_SET : strcmp(t.text, "when") == 0 ? TOK_WHEN :
                     strcmp(t.text, "AETH") == 0 ? TOK_AETH :
                     strcmp(t.text, "VRA") == 0 ? TOK_VRA : strcmp(t.text, "KAEL") == 0 ? TOK_KAEL :
                     strcmp(t.text, "VAER") == 0 ? TOK_VAER : TOK_IDENT;
        } else if (isdigit((unsigned char)s[i])) {
            i32 value = 0; while (isdigit((unsigned char)s[i])) { value = value * 10 + s[i++] - '0'; }
            t.kind = TOK_NUMBER; t.number = value;
        } else {
            char c = s[i++]; t.kind = TOK_END;
            if (c == '.') t.kind = TOK_DOT; else if (c == '+') t.kind = TOK_PLUS; else if (c == '-') t.kind = TOK_MINUS;
            else if (c == '*') t.kind = TOK_STAR; else if (c == '/') t.kind = TOK_SLASH;
            else if (c == '^') t.kind = TOK_CARET;
            else if (c == '(') t.kind = TOK_LPAREN; else if (c == ')') t.kind = TOK_RPAREN;
            else if (c == '{') t.kind = TOK_LBRACE; else if (c == '}') t.kind = TOK_RBRACE;
            else if (c == '\'') t.kind = TOK_APOSTROPHE;
            else if (c == '!') t.kind = TOK_NOT;
            else if (c == '=' && s[i] == '=') { ++i; t.kind = TOK_EQ; }
            else if (c == '=' && s[i] == '>') { ++i; t.kind = TOK_ARROW; }
            else if (c == '=') t.kind = TOK_ASSIGN;
            else if (c == '<' && s[i] == '=') { ++i; t.kind = TOK_LE; }
            else if (c == '<') t.kind = TOK_LT; else if (c == '>' && s[i] == '=') { ++i; t.kind = TOK_GE; }
            else if (c == '>') t.kind = TOK_GT;
            else if (c == '&' && s[i] == '&') { ++i; t.kind = TOK_AND; }
            else if (c == '|' && s[i] == '|') { ++i; t.kind = TOK_OR; }
            else { fail(p, AETHRAN_ERR_LEX, t.offset, "unknown character"); return false; }
        }
        if (!push_token(p, t)) return false;
    }
    return push_token(p, (Token){ TOK_END, 0, i, { 0 } });
}

static Token *peek(Parser *p) { return &p->tokens[p->at]; }
static bool accept(Parser *p, TokenKind kind) { if (peek(p)->kind != kind) return false; ++p->at; return true; }
static bool expect(Parser *p, TokenKind kind, const char *message) { if (accept(p, kind)) return true; fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, message); return false; }

static u16 node(Parser *p, Node n)
{
    if (p->program->count >= AETHRAN_MAX_NODES) { fail(p, AETHRAN_ERR_LIMIT, peek(p)->offset, "AST node limit exceeded"); return 0; }
    if (n.depth > p->program->depth) p->program->depth = n.depth;
    u16 index = p->program->count++;
    p->program->nodes[index] = n;
    return index;
}

static bool property_name(const char *name, Property *out)
{
    if (strcmp(name, "NARA") == 0) *out = PROP_HEALTH;
    else if (strcmp(name, "NARA_MAX") == 0) *out = PROP_MAX_HEALTH;
    else if (strcmp(name, "KOR") == 0) *out = PROP_GOLD;
    else return false;
    return true;
}

static bool property_transformable(Property property)
{
    (void)property;
    return false;
}

static u16 parse_expr(Parser *p, u32 depth);

static u16 parse_atom(Parser *p, u32 depth)
{
    Token *t = peek(p);
    if (t->kind == TOK_NUMBER) { ++p->at; return node(p, (Node){ NODE_NUMBER, depth, { .number = t->number } }); }
    if (t->kind == TOK_IDENT) {
        ++p->at;
        Property prop; if (!property_name(t->text, &prop)) { fail(p, AETHRAN_ERR_SEMANTIC, t->offset, "unknown ÆTHRAN term"); return 0; }
        return node(p, (Node){ NODE_PROPERTY, depth, { .property = prop } });
    }
    if (accept(p, TOK_LPAREN)) { u16 n = parse_expr(p, depth + 1); expect(p, TOK_RPAREN, "expected closing parenthesis"); return n; }
    fail(p, AETHRAN_ERR_PARSE, t->offset, "expected scalar expression"); return 0;
}

static u16 parse_power(Parser *p, u32 depth)
{
    if (depth > AETHRAN_MAX_DEPTH) { fail(p, AETHRAN_ERR_LIMIT, peek(p)->offset, "expression nesting limit exceeded"); return 0; }
    u16 left = parse_atom(p, depth); if (p->error && p->error->status != AETHRAN_OK) return left;
    if (accept(p, TOK_CARET)) {
        u16 right = parse_power(p, depth + 1);
        left = node(p, (Node){ NODE_BINARY, depth, { .binary = { BIN_POW, left, right } } });
    }
    return left;
}

static u16 parse_product(Parser *p, u32 depth)
{
    u16 left = parse_power(p, depth);
    while (peek(p)->kind == TOK_STAR || peek(p)->kind == TOK_SLASH) {
        TokenKind k = peek(p)->kind; ++p->at; u16 right = parse_power(p, depth + 1);
        left = node(p, (Node){ NODE_BINARY, depth, { .binary = { (u8)(k == TOK_STAR ? BIN_MUL : BIN_DIV), left, right } } });
    }
    return left;
}

static u16 parse_expr(Parser *p, u32 depth)
{
    u16 left = parse_product(p, depth);
    while (peek(p)->kind == TOK_PLUS || peek(p)->kind == TOK_MINUS) {
        TokenKind k = peek(p)->kind; ++p->at; u16 right = parse_product(p, depth + 1);
        left = node(p, (Node){ NODE_BINARY, depth, { .binary = { (u8)(k == TOK_PLUS ? BIN_ADD : BIN_SUB), left, right } } });
    }
    return left;
}

static u16 parse_condition(Parser *p, u32 depth)
{
    u16 left = parse_expr(p, depth); TokenKind k = peek(p)->kind;
    if (!(k >= TOK_LT && k <= TOK_OR)) { fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "expected comparison"); return 0; }
    ++p->at; u16 right = parse_expr(p, depth + 1);
    u8 op = (u8)(k == TOK_LT ? CMP_LT : k == TOK_LE ? CMP_LE : k == TOK_GT ? CMP_GT : k == TOK_GE ? CMP_GE : k == TOK_EQ ? CMP_EQ : k == TOK_AND ? CMP_AND : CMP_OR);
    u16 result = node(p, (Node){ NODE_COMPARE, depth, { .compare = { op, left, right } } });
    while (peek(p)->kind == TOK_AND || peek(p)->kind == TOK_OR) {
        TokenKind logic = peek(p)->kind; ++p->at;
        u16 next = parse_condition(p, depth + 1);
        result = node(p, (Node){ NODE_COMPARE, depth, { .compare = { (u8)(logic == TOK_AND ? CMP_AND : CMP_OR), result, next } } });
    }
    return result;
}

static u16 parse_set(Parser *p, u32 depth)
{
    if (!expect(p, TOK_SET, "expected set")) return 0;
    if (peek(p)->kind != TOK_IDENT) { fail(p, AETHRAN_ERR_SEMANTIC, peek(p)->offset, "expected ÆTHRAN term"); return 0; }
    Property prop; if (!property_name(peek(p)->text, &prop) || !property_transformable(prop)) {
        fail(p, AETHRAN_ERR_SEMANTIC, peek(p)->offset, "read-only ÆTHRAN term"); return 0;
    }
    ++p->at; if (!expect(p, TOK_ASSIGN, "expected assignment")) return 0;
    u16 value = parse_expr(p, depth + 1);
    return node(p, (Node){ NODE_SET, depth, { .set = { prop, value } } });
}

static u16 parse_transform_block(Parser *p, u32 depth)
{
    if (!accept(p, TOK_VRA)) { fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "expected transformation section"); return 0; }
    if (peek(p)->kind == TOK_VRA) ++p->at;
    if (!expect(p, TOK_LBRACE, "expected transformation block")) return 0;
    if (peek(p)->kind == TOK_IDENT && strcmp(peek(p)->text, "SAETH") == 0) {
        ++p->at;
        if (peek(p)->kind != TOK_IDENT) { fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "expected spell form"); return 0; }
        SpellShape shape;
        if (strcmp(peek(p)->text, "RAK") == 0) shape = SPELL_SHAPE_PROJECTILE;
        else if (strcmp(peek(p)->text, "VOR") == 0) shape = SPELL_SHAPE_CONE;
        else if (strcmp(peek(p)->text, "THYR") == 0) shape = SPELL_SHAPE_STRIKE;
        else if (strcmp(peek(p)->text, "NETH") == 0) shape = SPELL_SHAPE_SUMMON;
        else if (strcmp(peek(p)->text, "MOR") == 0) shape = SPELL_SHAPE_CORPSE;
        else { fail(p, AETHRAN_ERR_SEMANTIC, peek(p)->offset, "unknown spell form"); return 0; }
        ++p->at;
        if (!expect(p, TOK_RBRACE, "expected end of transformation block")) return 0;
        return node(p, (Node){ NODE_SPELL, depth, { .spell_shape = (u8)shape } });
    }
    if (peek(p)->kind != TOK_IDENT) {
        fail(p, AETHRAN_ERR_SEMANTIC, peek(p)->offset, "expected ÆTHRAN term"); return 0;
    }
    Property prop; if (!property_name(peek(p)->text, &prop) || !property_transformable(prop)) {
        fail(p, AETHRAN_ERR_SEMANTIC, peek(p)->offset, "read-only ÆTHRAN term"); return 0;
    }
    ++p->at;
    if (!expect(p, TOK_ASSIGN, "expected assignment")) return 0;
    u16 value = parse_expr(p, depth + 1);
    if (!expect(p, TOK_RBRACE, "expected end of transformation block")) return 0;
    return node(p, (Node){ NODE_SET, depth, { .set = { prop, value } } });
}

static u16 parse_condition_block(Parser *p, u32 depth)
{
    if (!accept(p, TOK_KAEL)) { fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "expected condition section"); return 0; }
    if (peek(p)->kind == TOK_KAEL) ++p->at;
    if (!expect(p, TOK_LBRACE, "expected condition block")) return 0;
    u16 condition = parse_condition(p, depth + 1);
    if (!expect(p, TOK_RBRACE, "expected end of condition block")) return 0;
    return condition;
}

static AethranStatus parse(Parser *p)
{
    if (peek(p)->kind == TOK_END) { fail(p, AETHRAN_ERR_EMPTY, 0, "empty construction"); return AETHRAN_ERR_EMPTY; }
    u16 root;
    if (peek(p)->kind == TOK_FORMULA_START) {
        ++p->at;
        for (u32 i = p->at; p->tokens[i].kind != TOK_END && p->tokens[i].kind != TOK_FORMULA_END; ++i) {
            if (p->tokens[i].kind != TOK_IDENT) continue;
            const char *name = p->tokens[i].text;
            if (strncmp(name, "IRON_", 5) == 0) p->program->forced_damage_type = DAMAGE_PHYSICAL;
            else if (strncmp(name, "GRAVE_", 6) == 0) p->program->forced_damage_type = DAMAGE_NECROTIC;
            else if (strncmp(name, "STORM_", 6) == 0) p->program->forced_damage_type = DAMAGE_LIGHTNING;
            else if (strncmp(name, "EMBER_", 6) == 0) p->program->forced_damage_type = DAMAGE_FIRE;
            else if (strncmp(name, "RIME_", 5) == 0) p->program->forced_damage_type = DAMAGE_COLD;
            unsigned outer, middle, inner;
            if (sscanf(name, "%*[^_]_%*[^_]_O%u_M%u_I%u", &outer, &middle, &inner) == 3) {
                p->program->ring_outer = (u8)PG_MIN(outer, 3u);
                p->program->ring_middle = (u8)PG_MIN(middle, 3u);
                p->program->ring_inner = (u8)PG_MIN(inner, 3u);
            }
        }
        while (!((peek(p)->kind == TOK_VRA || peek(p)->kind == TOK_KAEL) && p->tokens[p->at + 1].kind == TOK_LBRACE) &&
               peek(p)->kind != TOK_END && peek(p)->kind != TOK_FORMULA_END) ++p->at;
        u16 action = 0;
        u16 condition = 0;
        if (peek(p)->kind == TOK_VRA) action = parse_transform_block(p, 1);
        if (peek(p)->kind == TOK_KAEL) condition = parse_condition_block(p, 1);
        if (!accept(p, TOK_VAER)) { fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "expected result section"); return p->error->status; }
        if (peek(p)->kind == TOK_VAER) ++p->at;
        if (!expect(p, TOK_FORMULA_END, "expected formula terminator")) return p->error->status;
        root = action ? (condition ? node(p, (Node){ NODE_GUARD, 0, { .guard = { condition, action } } }) : action) : condition;
    } else if (peek(p)->kind == TOK_WHEN) {
        ++p->at; u16 condition = parse_condition(p, 1); if (!expect(p, TOK_ARROW, "expected =>")) return p->error->status;
        u16 action = parse_set(p, 1); root = node(p, (Node){ NODE_GUARD, 0, { .guard = { condition, action } } });
    } else root = parse_set(p, 0);
    if (peek(p)->kind != TOK_END) fail(p, AETHRAN_ERR_PARSE, peek(p)->offset, "unexpected tokens after construction");
    p->program->root = root; p->program->cost = p->program->count;
    return p->error->status;
}

AethranStatus aethran_compile(const char *source, AethranProgram **out, AethranError *error)
{
    AethranError local_error = { AETHRAN_OK, 0, { 0 } };
    if (!error) error = &local_error;
    if (out) *out = NULL; *error = (AethranError){ AETHRAN_OK, 0, { 0 } };
    if (!source || !out) return AETHRAN_ERR_EMPTY;
    AethranProgram *program = calloc(1, sizeof *program); if (!program) return AETHRAN_ERR_LIMIT;
    program->forced_damage_type = 0xffu;
    Parser p = { source, { 0 }, 0, 0, program, error }; if (!lex(&p)) { free(program); return error->status; }
    AethranStatus status = parse(&p); if (status != AETHRAN_OK) { free(program); return status; }
    *out = program; return AETHRAN_OK;
}

void aethran_free(AethranProgram *program) { free(program); }

static i32 value(const AethranProgram *p, u16 index, const SimState *sim, bool *ok)
{
    const Node *n = &p->nodes[index]; const PlayerState *ps = &sim->player;
    switch (n->kind) {
    case NODE_NUMBER: return n->as.number;
    case NODE_PROPERTY: if (n->as.property == PROP_HEALTH) return sim_player(sim)->health; if (n->as.property == PROP_MAX_HEALTH) return sim_player(sim)->max_health; return (i32)ps->gold;
    case NODE_BINARY: {
        i32 a = value(p, n->as.binary.left, sim, ok), b = value(p, n->as.binary.right, sim, ok);
        if (n->as.binary.op == BIN_ADD) return a + b;
        if (n->as.binary.op == BIN_SUB) return a - b;
        if (n->as.binary.op == BIN_MUL) return a * b;
        if (n->as.binary.op == BIN_POW) {
            if (b < 0 || b > 16) { *ok = false; return 0; }
            i32 result = 1; for (i32 i = 0; i < b; ++i) result *= a; return result;
        }
        if (!b) { *ok = false; return 0; }
        return a / b;
    }
    default: *ok = false; return 0;
    }
}

static bool condition(const AethranProgram *p, u16 index, const SimState *sim)
{
    const Node *n = &p->nodes[index];
    if (n->as.compare.op == CMP_AND) return condition(p, n->as.compare.left, sim) && condition(p, n->as.compare.right, sim);
    if (n->as.compare.op == CMP_OR) return condition(p, n->as.compare.left, sim) || condition(p, n->as.compare.right, sim);
    bool ok = true; i32 a = value(p, n->as.compare.left, sim, &ok), b = value(p, n->as.compare.right, sim, &ok); if (!ok) return false;
    switch (n->as.compare.op) { case CMP_LT: return a < b; case CMP_LE: return a <= b; case CMP_GT: return a > b; case CMP_GE: return a >= b; case CMP_EQ: return a == b; default: return false; }
}

AethranStatus aethran_execute(const AethranProgram *p, SimState *sim,
                              AethranResources *resources, AethranError *error)
{
    if (error) *error = (AethranError){ AETHRAN_OK, 0, { 0 } }; if (!p || !sim) return AETHRAN_ERR_SEMANTIC;
    if (!resources || resources->energy < p->cost) {
        if (error) { error->status = AETHRAN_ERR_RESOURCE; snprintf(error->message, sizeof error->message, "insufficient AETHRAN energy"); }
        return AETHRAN_ERR_RESOURCE;
    }
    const Node *root = &p->nodes[p->root];
    if (root->kind == NODE_COMPARE) return AETHRAN_OK;
    if (root->kind == NODE_GUARD && !condition(p, root->as.guard.condition, sim)) return AETHRAN_OK;
    const Node *set = root->kind == NODE_GUARD ? &p->nodes[root->as.guard.action] : root;
    if (set->kind == NODE_SPELL) {
        if (!sim_forge_spell(sim, set->as.spell_shape)) {
            if (error) { error->status = AETHRAN_ERR_RESOURCE; snprintf(error->message, sizeof error->message, "spell forge unavailable"); }
            return AETHRAN_ERR_RESOURCE;
        }
        if (p->forced_damage_type != 0xffu) {
            PlayerState *ps = &sim->player;
            int index = generated_index_for_id((SpellId)ps->slot_spell[ps->altar_spell]);
            if (index >= 0 && index < SPELL_GENERATED_COUNT) {
                GeneratedSpell *forged = &ps->crafted_spells[index];
                u32 percent = 100u + (u32)p->ring_outer * 4u + (u32)p->ring_middle * 9u + (u32)p->ring_inner * 15u;
                forged->damage_type = p->forced_damage_type;
                forged->damage = PG_MAX((i32)(((i64)forged->damage * percent + 50) / 100), 1);
                if (p->ring_inner == 3 && forged->tier < 3) forged->tier++;
            }
        }
        resources->energy -= p->cost;
        return AETHRAN_OK;
    }
    if (set->kind != NODE_SET) return AETHRAN_ERR_SEMANTIC;
    if (!property_transformable(set->as.set.property)) {
        if (error) { error->status = AETHRAN_ERR_SEMANTIC; snprintf(error->message, sizeof error->message, "read-only ÆTHRAN term"); }
        return AETHRAN_ERR_SEMANTIC;
    }
    resources->energy -= p->cost;
    return AETHRAN_OK;
}

const char *aethran_status_string(AethranStatus status)
{
    switch (status) { case AETHRAN_OK: return "valid"; case AETHRAN_ERR_EMPTY: return "empty"; case AETHRAN_ERR_LEX: return "lexical error"; case AETHRAN_ERR_PARSE: return "syntax error"; case AETHRAN_ERR_TYPE: return "type error"; case AETHRAN_ERR_SEMANTIC: return "semantic error"; case AETHRAN_ERR_RESOURCE: return "resource error"; case AETHRAN_ERR_LIMIT: return "limit exceeded"; }
    return "unknown error";
}

u32 aethran_cost(const AethranProgram *program) { return program ? program->cost : 0; }
u32 aethran_max_depth(const AethranProgram *program) { return program ? program->depth : 0; }

bool aethran_preview(const AethranProgram *program, AethranPreview *preview)
{
    if (!program || !preview) return false;
    *preview = (AethranPreview){ .cost = program->cost, .depth = program->depth };
    const Node *root = &program->nodes[program->root];
    const Node *action = root;
    if (root->kind == NODE_GUARD) {
        preview->has_guard = true;
        action = &program->nodes[root->as.guard.action];
    }
    if (action->kind == NODE_SPELL) {
        preview->has_action = true;
        preview->spell_shape = action->as.spell_shape;
    }
    return true;
}
