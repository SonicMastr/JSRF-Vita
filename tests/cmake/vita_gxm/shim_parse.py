"""A small parser for the VitaSDK headers the libgxm recording shim copies from (plan Task 25).

It understands exactly the constructs <psp2/gxm.h>, <psp2/display.h>, <psp2/kernel/sysmem.h>, <psp2/kernel/error.h>
and <psp2/sysmodule.h> use: #define lines, typedef enum/struct/callback/alias statements, VITASDK_BUILD_ASSERT_EQ lines and
function prototypes. Anything else is an error, so a header update that adds a construct stops the generator instead of
silently dropping it.

Shared by generate_shim.py (writes the shim's headers and call wrappers) and check_sdk_agreement.py (compares the shim's
headers with the real ones). Python 3.8 or newer; no third-party modules.
"""
import re

IDENT = re.compile(r"\b(?:Sce[A-Za-z0-9_]*|SCE_[A-Za-z0-9_]*)\b")


class Item:
    """One top-level declaration."""

    def __init__(self, kind, name, text, provides, deps, index):
        self.kind = kind          # 'define', 'type', 'func', 'assert'
        self.name = name          # the declared name (for an assert: the type it checks)
        self.text = text          # normalized source of the declaration, no comments, no trailing newline
        self.provides = provides  # names this item makes available (a type, its enumerators, a macro)
        self.deps = deps          # SDK names the text uses
        self.index = index        # order in the source, so output keeps the SDK's order
        self.complete = False     # for a type: True when it is an enum or a struct with a body
        self.enumerators = []     # for an enum: [(name, source line)]
        self.size = None          # for an assert: the SDK's sizeof


def _strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def _split_statements(text):
    """Split at ';' outside braces and parentheses. A stray closing brace (extern "C" {) is ignored."""
    statements = []
    depth_brace = depth_paren = 0
    current = []
    for char in text:
        if char == "{":
            depth_brace += 1
        elif char == "}":
            if depth_brace == 0:
                continue
            depth_brace -= 1
        elif char == "(":
            depth_paren += 1
        elif char == ")":
            depth_paren -= 1
        current.append(char)
        if char == ";" and depth_brace == 0 and depth_paren == 0:
            statements.append("".join(current).strip())
            current = []
    rest = "".join(current).strip()
    if rest:
        raise ValueError("text after the last statement: " + rest[:80])
    return statements


def _normalize(text):
    return re.sub(r"[ \t]+", " ", text.strip())


def _enum_body(statement):
    body = statement[statement.index("{") + 1:statement.rindex("}")]
    entries = []
    depth = 0
    current = []
    for char in body:
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
        if char == "," and depth == 0:
            entries.append("".join(current))
            current = []
        else:
            current.append(char)
    if "".join(current).strip():
        entries.append("".join(current))
    result = []
    for entry in entries:
        entry = _normalize(entry)
        if not entry:
            continue
        result.append((re.match(r"\w+", entry).group(0), entry))
    return result


def parse_header(text, first_index=0, shim=False):
    """Return the list of Items of one header's text. shim=True accepts what generate_shim.py adds to its output
    (an include guard, MSVC pragmas, static_assert sizes); the SDK's own headers are parsed strictly."""
    text = text.replace("\\\n", " ")
    items = []
    index = first_index
    lines = []
    for line in text.split("\n"):
        stripped = line.strip()
        if stripped.startswith("#"):
            directive = stripped.lstrip("#").strip()
            if directive.startswith("define"):
                # Keep the macro whole: strip comments first (the // comment would otherwise end up in the shim).
                body = _strip_comments(stripped)
                match = re.match(r"#\s*define\s+(\w+)(.*)$", body)
                name = match.group(1)
                if name.startswith(("_PSP2", "_VITASDK", "JSRF_VITA_GXM_SHIM_")):
                    continue  # include guard
                if "(" in match.group(0).split(None, 2)[1] and not match.group(2).startswith(" "):
                    raise ValueError("function-like macro not supported: " + stripped)
                deps = set(IDENT.findall(match.group(2)))
                items.append(Item("define", name, _normalize(body), {name}, deps, index))
                index += 1
            elif shim and re.match(r"(pragma|if|endif)\b", directive):
                continue    # the generated headers' MSVC warning pragma and its #if
            elif re.match(r"(include|ifdef|ifndef|endif|else|if)\b", directive):
                if directive.startswith(("else", "if ")) or directive.startswith("if(") or directive == "if":
                    raise ValueError("conditional not supported: " + stripped)
                if directive.startswith("ifdef") and "__cplusplus" not in directive and "ENABLE_VITASDK" not in directive:
                    raise ValueError("conditional not supported: " + stripped)
            else:
                raise ValueError("unknown directive: " + stripped)
            continue
        lines.append(line)
    code = _strip_comments("\n".join(lines))
    code = re.sub(r'extern\s+"C"\s*\{', " ", code)
    for statement in _split_statements(code):
        statement = _normalize(statement)
        sized = re.match(r"static_assert\(\s*sizeof\(void\*\)\s*!=\s*4\s*\|\|\s*sizeof\((\w+)\)\s*==\s*(\d+)", statement)
        if shim and sized:
            item = Item("assert", sized.group(1), statement, set(), {sized.group(1)}, index)
            item.size = int(sized.group(2))
            items.append(item)
            index += 1
            continue
        match = re.match(r"VITASDK_BUILD_ASSERT_EQ\(\s*(\w+)\s*,\s*(\w+)\s*\)\s*;?$", statement)
        if match:
            item = Item("assert", match.group(2), statement, set(), {match.group(2)}, index)
            item.size = int(match.group(1), 0)
            items.append(item)
        elif statement.startswith("typedef"):
            items.append(_parse_typedef(statement, index))
        else:
            items.append(_parse_function(statement, index))
        index += 1
    return items


def _parse_typedef(statement, index):
    body = re.match(r"typedef\s+(enum|struct|union)\s*(\w*)\s*\{", statement)
    if body:
        name = re.search(r"\}\s*(\w+)\s*;$", statement).group(1)
        provides = {name}
        enumerators = []
        if body.group(1) == "enum":
            enumerators = _enum_body(statement)
            provides |= {e[0] for e in enumerators}
        deps = set(IDENT.findall(statement)) - provides
        item = Item("type", name, statement, provides, deps, index)
        item.complete = True
        item.enumerators = enumerators
        return item
    callback = re.match(r"typedef\s+.*?\(\s*(\w+)\s*\)\s*\(.*\)\s*;$", statement)
    if callback:
        name = callback.group(1)
    else:
        match = re.search(r"(\w+)\s*;$", statement)
        if not match:
            raise ValueError("cannot parse typedef: " + statement)
        name = match.group(1)
    deps = set(IDENT.findall(statement)) - {name}
    return Item("type", name, statement, {name}, deps, index)


def split_parameters(text):
    """Split a prototype's parameter list. Returns [] for 'void' and for an empty list."""
    text = text.strip()
    if text in ("", "void"):
        return []
    parts = []
    depth = 0
    current = []
    for char in text:
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
        if char == "," and depth == 0:
            parts.append("".join(current).strip())
            current = []
        else:
            current.append(char)
    parts.append("".join(current).strip())
    return parts


def parse_parameter(text):
    """Return (type, name) of one parameter ('const SceGxmTexture *texture' -> ('const SceGxmTexture *', 'texture'))."""
    match = re.match(r"^(.*?)(\w+)$", text.strip())
    if not match or not match.group(1).strip():
        raise ValueError("parameter without a name: " + text)
    return match.group(1).strip(), match.group(2)


def _parse_function(statement, index):
    match = re.match(r"^(.*?)\b((?:sce|ksce)\w+)\s*\((.*)\)\s*;$", statement)
    if not match:
        raise ValueError("cannot parse declaration: " + statement)
    return_type = match.group(1).strip()
    name = match.group(2)
    parameters = [parse_parameter(p) for p in split_parameters(match.group(3))]
    deps = set(IDENT.findall(statement)) - {name}
    item = Item("func", name, statement, {name}, deps, index)
    item.return_type = return_type
    item.parameters = parameters
    return item


def format_function(item):
    """The prototype as the shim writes it: 'ret name(type a, type b);'."""
    ret = item.return_type
    separator = "" if ret.endswith("*") else " "
    arguments = ", ".join(("%s%s%s" % (t, "" if t.endswith("*") else " ", n)) for t, n in item.parameters)
    return "%s%s%s(%s);" % (ret, separator, item.name, arguments if arguments else "void")
