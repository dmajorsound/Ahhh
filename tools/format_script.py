# Rationale (2026-12-10, 1.5.5 cleanup, Bernd's request for readable code): lines of at most 128 characters, a comment above the
# code it explains; only line breaks and comments move, so the sound stays bit-identical.
# Line-width formatter for the plug-in script:  python3 tools/format_script.py jsfx/Ahh.jsfx [limit]
#
# Keeps the script readable without touching what it does. Only line breaks and the place of comments change:
#   - a trailing comment that makes its line too long moves onto its own line(s) above the code,
#   - a code line that is too long is broken between statements (after ';') and filled up to the limit again;
#     a statement that is still too long is opened at its first group of statements:
#         head (                      <- "cond ? (", "loop(n,", "function f(a) ("
#           the statements inside     <- two spaces deeper
#         ) tail
#     and a single long expression (a sum, a chain of ?: choices, a call with long arguments) is broken at an
#     operator, as far outside its brackets as possible,
#   - a comment line that is too long is wrapped; the rest of its paragraph flows on.
# The header of the script (everything above @init: the description and the slider lines) is left alone, and so are
# lines that hold a long text or data string - a string is never broken.
#
# Why this is safe: a line break is plain whitespace in the script language (EEL2), and every break is made between
# two tokens. The translated C++ must come out unchanged - check it after every run:
#     python3 tools/transpile.py jsfx/Ahh.jsfx gen && git diff --stat gen        (no difference expected)
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from eellex import TOK

LIMIT = 128      # the longest line the formatter writes; lines up to this length are never touched
STEP = '  '      # one level of indentation


def tokens(text):
    """The tokens of one line as (kind, start, end), whitespace dropped. None if the line does not lex."""
    out = []
    pos = 0
    while pos < len(text):
        m = TOK.match(text, pos)
        if not m:
            return None
        if m.lastgroup != 'ws':
            out.append((m.lastgroup, m.start(), m.end()))
        pos = m.end()
    return out


def wrap_comment(text, indent):
    """'// words ...' as lines of at most LIMIT characters, each starting with indent + '// '."""
    lines = []
    cur = ''
    for word in text[2:].strip().split(' '):
        if cur and len(indent) + 3 + len(cur) + 1 + len(word) > LIMIT:
            lines.append(cur)
            cur = word
        else:
            cur = (cur + ' ' + word) if cur else word
    if cur:
        lines.append(cur)
    return [indent + '// ' + line for line in lines]


def statements(text):
    """Splits after every ';' between sibling statements: a ';' at the lowest bracket depth reached so far."""
    parts = []
    start = 0
    depth = 0
    lowest = 0
    for kind, a, b in tokens(text):
        if kind != 'op':
            continue
        s = text[a:b]
        if s in '([':
            depth += 1
        elif s in ')]':
            depth -= 1
            lowest = min(lowest, depth)
        elif s == ';' and depth == lowest:
            parts.append(text[start:b].strip())
            start = b
    rest = text[start:].strip()
    if rest:
        parts.append(rest)
    return parts


def open_group(text):
    """The first '(' between sibling statements whose group holds statements itself: (head, inner, tail) or None.
    A group whose closing bracket is on a later line of the script counts as well (tail is empty then)."""
    tk = tokens(text)
    depth = 0
    lowest = 0
    for i, (kind, a, b) in enumerate(tk):
        if kind != 'op':
            continue
        s = text[a:b]
        if s in ')]':
            depth -= 1
            lowest = min(lowest, depth)
        elif s == '[':
            depth += 1
        elif s == '(':
            if depth == lowest:
                # walk to the matching ')': is there a ';' inside (at any depth), and where is the first ','?
                inner_depth = 1
                has_statements = False
                first_comma = None
                j = i + 1
                while j < len(tk) and inner_depth > 0:
                    k2, a2, b2 = tk[j]
                    s2 = text[a2:b2]
                    if k2 == 'op':
                        if s2 in '([':
                            inner_depth += 1
                        elif s2 in ')]':
                            inner_depth -= 1
                        elif s2 == ';':
                            has_statements = True
                        elif s2 == ',' and inner_depth == 1 and first_comma is None and not has_statements:
                            first_comma = b2
                    j += 1
                closed = inner_depth == 0
                if has_statements and (closed or j == len(tk)):
                    close = tk[j - 1][1] if closed else len(text)
                    head_end = b
                    # loop(count, body): the count stays on the head line
                    if i > 0 and text[tk[i - 1][1]:tk[i - 1][2]].lower() == 'loop' and first_comma:
                        head_end = first_comma
                    head = text[:head_end].rstrip()
                    inner = text[head_end:close].strip()
                    tail = text[close:].strip()
                    if inner:
                        return head, inner, tail
            depth += 1
    return None


def break_expression(text, indent):
    """One long statement without statement groups: breaks before ':' '+' '-' '*' '||' '&&' or after ',' - at the
    shallowest bracket depth to be found in the second half of each line. Continuation lines sit two levels deeper."""
    out = []
    cur_indent = indent
    while len(cur_indent) + len(text) > LIMIT:
        room = LIMIT - len(cur_indent)
        depth = 0
        best = None                                   # (depth, position)
        for kind, a, b in tokens(text):
            if kind != 'op':
                continue
            s = text[a:b]
            if s in '([':
                depth += 1
            elif s in ')]':
                depth -= 1
            spaced = a > 0 and text[a - 1] == ' ' and b < len(text) and text[b] == ' '
            cut = None
            if s == ',' and b < len(text) and text[b] == ' ':
                cut = b                               # after the comma
            elif s in (':', '+', '-', '*', '||', '&&') and spaced:
                cut = a                               # before the operator
            if cut is not None and room * 0.45 <= cut <= room and (best is None or depth <= best[0]):
                best = (depth, cut)
        if best is None:
            break                                     # nothing to break at (a long string): the line stays long
        out.append(cur_indent + text[:best[1]].rstrip())
        text = text[best[1]:].lstrip()
        cur_indent = indent + STEP + STEP
    out.append(cur_indent + text)
    return out


def layout(text, indent):
    """Code (no comment) as lines of at most LIMIT characters where that is possible."""
    text = text.strip()
    if len(indent) + len(text) <= LIMIT:
        return [indent + text]
    out = []
    cur = ''
    for part in statements(text):
        if len(indent) + len(part) > LIMIT:
            if cur:
                out.append(indent + cur)
                cur = ''
            group = open_group(part)
            if group:
                head, inner, tail = group
                out.extend(break_expression(head, indent))
                out.extend(layout(inner, indent + STEP))
                if tail:
                    out.extend(layout(tail, indent))
            else:
                out.extend(break_expression(part, indent))
        elif cur and len(indent) + len(cur) + 1 + len(part) > LIMIT:
            out.append(indent + cur)
            cur = part
        else:
            cur = (cur + ' ' + part) if cur else part
    if cur:
        out.append(indent + cur)
    return out


def format_line(line):
    """One line of a code section -> the lines that replace it."""
    if len(line) <= LIMIT or '\t' in line:
        return [line]
    indent = line[:len(line) - len(line.lstrip(' '))]
    body = line.strip()
    tk = tokens(body)
    if tk is None or any(kind == 'bc' for kind, a, b in tk):
        return [line]                                 # does not lex, or holds a /* */ comment: left alone
    if body.startswith('//'):
        return wrap_comment(body, indent)
    comment = None
    code = body
    if tk and tk[-1][0] == 'lc':
        comment = body[tk[-1][1]:]
        code = body[:tk[-1][1]].rstrip()
    out = []
    if comment:
        # several comments on one line ("// a   // b"): one line each
        for part in re.split(r'\s{2,}//\s*', comment[2:].strip()):
            out.extend(wrap_comment('// ' + part, indent))
    return out + layout(code, indent)


def running_text(line):
    """A comment line of plain words: '// words' - not a ruler, not a table row, not indented inside the comment."""
    t = line.strip()
    return t.startswith('// ') and not t.startswith(('//  ', '// --', '// =='))


def format_script(src):
    out = []
    in_code = False                                   # past the first @section line
    in_block_comment = False
    i = 0
    while i < len(src):
        line = src[i]
        i += 1
        if line.startswith('@'):
            in_code = True
            out.append(line)
            continue
        if not in_code:
            out.append(line)
            continue
        if in_block_comment or ('/*' in line and '*/' not in line):
            in_block_comment = '*/' not in line if in_block_comment else True
            out.append(line)
            continue
        line = line.rstrip()
        if len(line) > LIMIT and running_text(line):
            # a long comment line: the following lines of the same paragraph join in, then all of it is wrapped
            indent = line[:len(line) - len(line.lstrip(' '))]
            text = line.strip()
            while (i < len(src) and running_text(src[i]) and src[i].startswith(indent + '//')
                   and src[i - 1].rstrip()[-1:] not in '.:;)'):
                text += ' ' + src[i].strip()[3:]
                i += 1
            out.extend(wrap_comment(text, indent))
            continue
        out.extend(format_line(line))
    return out


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit('usage: python3 tools/format_script.py jsfx/Ahh.jsfx [limit]')
    if len(sys.argv) > 2:
        LIMIT = int(sys.argv[2])
    path = sys.argv[1]
    before = open(path, encoding='utf-8').read().split('\n')
    after = format_script(before)
    for _ in range(8):                                # a broken line can leave a piece that is broken once more:
        again = format_script(after)                  # repeat until nothing changes, so a second run is a no-op
        if again == after:
            break
        after = again
    open(path, 'w', encoding='utf-8').write('\n'.join(after))
    too_long = sum(len(line) > LIMIT for line in after)
    print('format_script: %d -> %d lines, %d lines stay longer than %d characters (strings and data)'
          % (len(before), len(after), too_long, LIMIT))
