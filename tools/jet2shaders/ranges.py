"""Which saturates and clamps of a pixel program cannot change their argument, proven on the source.

A saturate is a min and a max on the GPU, so one that is proven to do nothing is two instructions, and one with a
single open side is one. The proof is interval arithmetic over the statements of main, a range for every component:

  - a texture read is in [0, 1]: every format the port makes is unsigned normalised (jet2/port/gxm/
    textures_vita.cpp, texture_formats.h, targets_vita.cpp). A Fetch with the blur taps is a weighted sum and is taken
    as unknown;
  - the register combiners' constants, the fog colour and the texture factor are in [0, 1]: the host unpacks each
    from a D3DCOLOR, a byte divided by 255 (Jet2 host/device.cpp Unpack, lines 2586-2591 and 3198-3204);
  - a saturated value, a product of two values in [0, 1], a lerp between two by a third and 1 - x of one are in [0, 1];
    a sum has a lower bound and no upper one;
  - an input of the pixel program declared COLOR0 or COLOR1 (the interpolated colours v0 and v1) is in [0, 1]: a vertex
    output of that semantic is kept in the parameter buffer as unsigned char4 (guide 5.5, references/dialogs-and-misc/
    Graphics_Internals_Guide.md:1063-1075), so at every vertex it is a byte over 255, and it is interpolated at full
    precision (line 1071), which gives an average of those;
  - everything else is unknown.

An average of bytes may be a few units in the last place over 1. No form of the generator's lets that grow into
something an 8-bit output shows (a scale by 4 of a few units is a few units), but 1 - such a colour may be just under
0, which a root, a power or a floor turns into a different number. A program that computes one of those from anything
but the fog distance is left as it is.

The program is read with the small grammar of the generator's main (declarations, assignments, discards, clip and
return). A statement it does not know leaves the whole program as it is, so a wrong proof is not possible from a form
that was never looked at.
"""
import math
import re

UNKNOWN = (-math.inf, math.inf)
UNIT = (0.0, 1.0)

UNIT_UNIFORMS = frozenset(('constant0', 'constant1', 'finalConstant0', 'finalConstant1', 'textureFactor', 'fogColor'))
TYPE = re.compile(r'(float|half|int)([234])?$')
SWIZZLE = re.compile(r'[xyzw]{1,4}$|[rgba]{1,4}$')
COMPONENT = {'x': 0, 'y': 1, 'z': 2, 'w': 3, 'r': 0, 'g': 1, 'b': 2, 'a': 3}

MAIN = re.compile(r'\b(?:float4|half4)\s+main\s*\([^)]*\)\s*:\s*SV_Target\s*\{')
MAIN_PARAMETER = re.compile(r'\bmain\s*\(\s*(\w+)\s+(\w+)')   # the struct and the name of main's input
COLOUR_MEMBER = re.compile(r'\b(?:float4|half4)\s+(\w+)\s*:\s*COLOR[01]\s*;')
# The functions that have no value, or jump, just under 0, and what one may take and stay safe: the fog's numbers.
REACH = re.compile(r'\b(?:pow|sqrt|rsqrt|log|log2|log10|floor|ceil|frac|fmod|step|sign)\s*\(')
FOG_NUMBERS = re.compile(r'\bi\.fog\b|\balphaReference\.[xyzw]\b|\b\d+\.?\d*(?:[eE][-+]?\d+)?[fh]?')
SINGLE_FETCH = re.compile(r'float4\s+(Fetch\d)\s*\(float2 uv\)\s*\{\s*return\s+\w+\.Sample\(\w+,\s*uv\);\s*\}')
TOKEN = re.compile(r'(?P<space>\s+|//[^\n]*|/\*.*?\*/)'
                   r'|(?P<number>(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?[fh]?)'
                   r'|(?P<name>[A-Za-z_]\w*)'
                   r'|(?P<op><=|>=|==|!=|&&|\|\||\+=|-=|\*=|/=|\+\+|--|[-+*/%()\[\]{}.,;=<>!?:&|])', re.S)


class Unknown(Exception):
    """A form the analysis was not written for: the program stays as it is."""


class Token:
    def __init__(self, match, offset):
        self.kind = match.lastgroup
        self.text = match.group()
        self.start = offset + match.start()
        self.end = offset + match.end()


def tokens_of(source, start, end):
    found, at = [], start
    while at < end:
        match = TOKEN.match(source, at, end)
        if match is None:
            raise Unknown('character %r' % source[at])
        if match.lastgroup != 'space':
            found.append(Token(match, 0))
        at = match.end()
    return found


# ------------------------------------------------------------------------------------------------------------------
# Ranges of values: a list of (low, high) pairs, one a component, or None when not even the width is known.

def smear(value, width):
    """`value` as `width` components: a scalar is repeated, a longer vector cut, a shorter one padded with unknown."""
    if value is None:
        return [UNKNOWN] * width
    if len(value) == 1:
        return value * width
    return (value + [UNKNOWN] * width)[:width]


def both(a, b):
    """Two operands as vectors of one width (None when neither width is known)."""
    if a is None and b is None:
        return None, None
    width = max(len(v) for v in (a, b) if v is not None)
    return smear(a, width), smear(b, width)


def combine(a, b, function):
    a, b = both(a, b)
    return None if a is None else [function(x, y) for x, y in zip(a, b)]


def times(x, y):
    corners = [0.0 if p == 0 or q == 0 else p * q for p in x for q in y]
    return min(corners), max(corners)


def plus(x, y):
    low, high = x[0] + y[0], x[1] + y[1]
    return (-math.inf if math.isnan(low) else low), (math.inf if math.isnan(high) else high)


def negated(x):
    return -x[1], -x[0]


def within(value, low, high):
    return value is not None and all(low <= lo and hi <= high for lo, hi in value)


def clamped(value, low, high):
    return [(min(max(lo, low), high), max(min(hi, high), low)) for lo, hi in value]


def interpolated(a, b, t):
    """lerp(a, b, t): between a and b when t is in [0, 1]."""
    a, b = both(a, b)
    if a is None or not within(t, 0.0, 1.0):
        return None
    return [(min(x[0], y[0]), max(x[1], y[1])) for x, y in zip(a, b)]


# ------------------------------------------------------------------------------------------------------------------
# The reader of main.

class Body:
    def __init__(self, source, tokens, fetches, colours):
        self.source = source
        self.tokens = tokens
        self.fetches = fetches
        self.colours = colours   # {(input's name, member)} of the interpolated colours
        self.at = 0
        self.values = {}
        self.widths = {}
        self.edits = []   # (start, end, text) of the source

    def peek(self, ahead=0):
        at = self.at + ahead
        return self.tokens[at].text if at < len(self.tokens) else None

    def take(self, expected=None):
        if self.at >= len(self.tokens) or (expected is not None and self.tokens[self.at].text != expected):
            raise Unknown('expected %r' % expected)
        self.at += 1
        return self.tokens[self.at - 1]

    def statements(self):
        while self.at < len(self.tokens):
            word = self.peek()
            if word in ('{', '}', ';'):
                self.take()
            elif word == 'if':
                self.discard()
            elif word == 'return':
                self.take()
                self.expression()
                self.take(';')
            elif word == 'clip':
                self.expression()
                self.take(';')
            elif word is not None and TYPE.match(word):
                self.declaration()
            else:
                self.assignment()

    def discard(self):
        """`if (condition) discard;` writes nothing, so the condition needs no range."""
        self.take('if')
        self.take('(')
        depth = 1
        while depth:
            word = self.take().text
            depth += 1 if word == '(' else -1 if word == ')' else 0
        self.take('discard')
        self.take(';')

    def declaration(self):
        match = TYPE.match(self.take().text)
        width = int(match.group(2) or 1)
        while True:
            name = self.take()
            if name.kind != 'name':
                raise Unknown('declaration')
            value = None
            if self.peek() == '=':
                self.take()
                value = self.expression()
            self.widths[name.text] = width
            self.values[name.text] = smear(value, width)
            if self.peek() != ',':
                break
            self.take()
        self.take(';')

    def assignment(self):
        name = self.take()
        if name.kind != 'name':
            raise Unknown('statement %r' % name.text)
        swizzle = None
        if self.peek() == '.':
            self.take()
            swizzle = self.take().text
            if not SWIZZLE.match(swizzle):
                raise Unknown('member write')
        operator = self.take().text
        if operator not in ('=', '*='):
            raise Unknown('statement')
        value = self.expression()
        self.take(';')
        old = self.values.get(name.text)
        if swizzle is None:
            width = self.widths.get(name.text, 4)
            new = smear(value, width)
            self.values[name.text] = combine(old, new, times) if operator == '*=' else new
            return
        written = smear(value, len(swizzle))
        components = smear(old, self.widths.get(name.text, 4))
        for letter, part in zip(swizzle, written):
            index = COMPONENT[letter]
            components[index] = times(components[index], part) if operator == '*=' else part
        self.values[name.text] = components

    def expression(self):
        value = self.product()
        while self.peek() in ('+', '-'):
            operator = self.take().text
            other = self.product()
            if operator == '-' and other is not None:
                other = [negated(x) for x in other]
            elif operator == '-':
                value = None
                continue
            value = combine(value, other, plus)
        if self.peek() == '?':
            raise Unknown('?:')
        return value

    def product(self):
        value = self.unary()
        while self.peek() in ('*', '/'):
            operator = self.take().text
            other = self.unary()
            value = combine(value, other, times) if operator == '*' else None
        return value

    def unary(self):
        if self.peek() == '-':
            self.take()
            value = self.unary()
            return None if value is None else [negated(x) for x in value]
        # a cast, `(float4)x`
        if self.peek() == '(' and self.peek(1) is not None and TYPE.match(self.peek(1)) and self.peek(2) == ')':
            self.take()
            match = TYPE.match(self.take().text)
            self.take(')')
            value = self.unary()
            return None if match.group(1) == 'int' else smear(value, int(match.group(2) or 1))
        return self.postfix()

    def postfix(self):
        start, name = self.at, self.peek()
        value = self.primary()
        while self.peek() in ('.', '['):
            if self.take().text == '[':
                self.expression()
                self.take(']')
                continue
            member = self.take().text
            if self.at == start + 3 and (name, member) in self.colours:   # the name, the dot and the member
                value = [UNIT] * 4
            elif self.peek() == '(':
                self.arguments()
                value = [UNIT] * 4 if member in ('Sample', 'SampleLevel') else None
            elif SWIZZLE.match(member):
                value = None if value is None else [value[COMPONENT[c]] if COMPONENT[c] < len(value) else
                                                    (value[0] if len(value) == 1 else UNKNOWN) for c in member]
                value = smear(value, len(member))
            else:
                value = None
        return value

    def primary(self):
        token = self.take()
        if token.kind == 'number':
            number = float(token.text.rstrip('fh'))
            return [(number, number)]
        if token.text == '(':
            value = self.expression()
            self.take(')')
            return value
        if token.kind != 'name':
            raise Unknown('token %r' % token.text)
        if self.peek() == '(':
            return self.call(token)
        if token.text in UNIT_UNIFORMS and token.text not in self.values:
            return [UNIT] * 4
        return self.values.get(token.text)

    def arguments(self):
        """The values of a call's arguments and the tokens that end them: each comma and the closing parenthesis."""
        self.take('(')
        values, ends = [], []
        while self.peek() != ')':
            values.append(self.expression())
            if self.peek() == ',':
                ends.append(self.take())
            elif self.peek() != ')':
                raise Unknown('argument list')
        ends.append(self.take(')'))
        return values, ends

    def call(self, name):
        values, ends = self.arguments()
        word = name.text
        if word == 'saturate' and len(values) == 1:
            return self.saturate(name, values[0], ends[-1])
        if word == 'clamp' and len(values) == 3:
            return self.clamp(name, values, ends)
        if word == 'lerp' and len(values) == 3:
            return interpolated(*values)
        if word in ('min', 'max') and len(values) == 2:
            choose = min if word == 'min' else max
            return combine(values[0], values[1], lambda x, y: (choose(x[0], y[0]), choose(x[1], y[1])))
        if word == 'dot' and len(values) == 2:
            products = combine(values[0], values[1], times)
            if products is None:
                return None
            total = (0.0, 0.0)
            for part in products:
                total = plus(total, part)
            return [total]
        match = TYPE.match(word)
        if match:
            return self.construct(int(match.group(2) or 1), values)
        return [UNIT] * 4 if word in self.fetches else None

    def construct(self, width, values):
        if any(value is None for value in values):
            return [UNKNOWN] * width
        flat = [component for value in values for component in value]
        return smear(flat, width)

    def saturate(self, name, value, close):
        if within(value, 0.0, 1.0):
            self.edits.append((name.start, name.end, ''))
        elif within(value, 0.0, math.inf):
            self.edits += [(name.start, name.end, 'min'), (close.start, close.start, ', 1')]
        elif within(value, -math.inf, 1.0):
            self.edits += [(name.start, name.end, 'max'), (close.start, close.start, ', 0')]
        return [UNIT] * 4 if value is None else clamped(value, 0.0, 1.0)

    def clamp(self, name, values, ends):
        value, low, high = values
        if low is None or high is None or len(low) != 1 or len(high) != 1 or low[0][0] != low[0][1] \
                or high[0][0] != high[0][1]:
            return None
        low, high = low[0][0], high[0][0]
        first_comma, second_comma, close = ends
        if within(value, low, high):
            self.edits += [(name.start, name.end, ''), (first_comma.start, close.start, '')]
        elif within(value, low, math.inf):
            # only the upper side is open: min(x, high)
            self.edits += [(name.start, name.end, 'min'), (first_comma.start, second_comma.end, ',')]
        elif within(value, -math.inf, high):
            self.edits += [(name.start, name.end, 'max'), (second_comma.start, close.start, '')]
        return [(low, high)] if value is None else clamped(value, low, high)


def colour_inputs(source):
    """{(input's name, member)} of the pixel program's inputs of semantic COLOR0 or COLOR1."""
    parameter = MAIN_PARAMETER.search(source)
    if parameter is None:
        return frozenset()
    struct = re.search(r'\bstruct\s+%s\s*\{([^}]*)\}' % parameter.group(1), source)
    if struct is None:
        return frozenset()
    members = re.sub(r'//[^\n]*', '', struct.group(1))
    return frozenset((parameter.group(2), member.group(1)) for member in COLOUR_MEMBER.finditer(members))


def reaches_below_zero(body):
    """Whether main computes a root, a power, a floor or the like of anything but the fog's numbers."""
    body = re.sub(r'//[^\n]*|/\*.*?\*/', '', body, flags=re.S)
    for call in REACH.finditer(body):
        depth, end = 1, call.end()
        while depth and end < len(body):
            depth += 1 if body[end] == '(' else -1 if body[end] == ')' else 0
            end += 1
        if re.search(r'[A-Za-z_]', FOG_NUMBERS.sub('', body[call.end():end - 1])):
            return True
    return False


def drop_proven_saturates(source):
    """`source` with every saturate and clamp of a pixel program's main that is proven to do nothing removed, and
    every one with a single open side cut to its min or max."""
    match = MAIN.search(source)
    if match is None:
        return source
    depth, end = 1, match.end()
    while depth and end < len(source):
        depth += 1 if source[end] == '{' else -1 if source[end] == '}' else 0
        end += 1
    colours = colour_inputs(source)
    if colours and reaches_below_zero(source[match.end():end - 1]):
        return source
    try:
        body = Body(source, tokens_of(source, match.end(), end - 1),
                    frozenset(m.group(1) for m in SINGLE_FETCH.finditer(source)), colours)
        body.statements()
    except Unknown:
        return source
    for start, stop, text in sorted(body.edits, reverse=True):
        source = source[:start] + text + source[stop:]
    return source
