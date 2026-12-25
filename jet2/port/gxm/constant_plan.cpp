#include "constant_plan.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "source_text.h"

namespace jet2::gxm {
namespace {

// ---- the source as tokens ------------------------------------------------------------------------------------------

// A large program has 5000 tokens, and it is read while a frame waits (source_text.h): nothing here allocates memory for
// a token or an instruction.

// What a character is to the tokens.
enum : uint8_t { kSign, kSpace, kName };
struct CharacterKinds {
    uint8_t of[256] = {};
    constexpr CharacterKinds() {
        for (int c = 0; c < 256; c++) {
            const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
            const bool blank = c == ' ' || c == '\t' || c == '\n' || c == '\r';
            of[c] = letter || (c >= '0' && c <= '9') ? kName : blank ? kSpace : kSign;
        }
    }
};
constexpr CharacterKinds kKinds;
uint8_t kind_of(char c) { return kKinds.of[static_cast<unsigned char>(c)]; }

// Names and numbers, and every other character by itself; comments left out.
std::vector<std::string_view> tokens_of(std::string_view source) {
    std::vector<std::string_view> tokens;
    tokens.reserve(source.size() / 2);   // the densest of the game's sources has a token every 2.4 characters
    const char *at = source.data(), *const last = at + source.size();
    while (at < last) {
        const char* const from = at++;
        const uint8_t kind = kind_of(*from);
        if (kind == kSpace) continue;
        if (kind == kName) {
            while (at < last && kind_of(*at) == kName) at++;
        } else if (*from == '/' && at < last && *at == '/') {
            while (at < last && *at != '\n') at++;
            continue;
        }
        tokens.emplace_back(from, static_cast<size_t>(at - from));
    }
    return tokens;
}

// A position in the tokens. Past the end every token is empty.
struct Reader {
    const std::vector<std::string_view>& tokens;
    size_t at = 0;

    std::string_view peek(size_t ahead = 0) const {
        return at + ahead < tokens.size() ? tokens[at + ahead] : std::string_view();
    }
    std::string_view next() {
        const std::string_view token = peek();
        at++;
        return token;
    }
    template <size_t N>
    bool take(const char (&expected)[N]) {
        if (!is(peek(), expected)) return false;
        at++;
        return true;
    }
    // Each in turn, as far as they are there.
    template <class... Words>
    bool take_all(const Words&... expected) {
        return (take(expected) && ...);
    }
    bool done() const { return at >= tokens.size(); }
};

// A number of at most four digits; -1 for anything else.
int number(std::string_view token) {
    if (token.empty() || token.size() > 4) return -1;
    int value = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') return -1;
        value = value * 10 + (c - '0');
    }
    return value;
}

// The N of a register name `letter`N below `count`; -1 for anything else.
int register_number(std::string_view token, char letter, int count) {
    if (token.size() < 2 || token[0] != letter) return -1;
    const int value = number(token.substr(1));
    return value >= 0 && value < count ? value : -1;
}

// ---- the buffer's layout -------------------------------------------------------------------------------------------

struct Member {
    std::string_view name;
    uint32_t first = 0;   // row
    uint32_t size = 0;    // rows an element
    uint32_t count = 1;   // elements
    std::vector<std::pair<std::string_view, uint32_t>> fields;   // of a struct: name and row in the element
};

// "a, b[16], c;" after the type, each element of `size` rows, from row `row` on.
bool read_names(Reader& r, uint32_t size, const std::vector<std::pair<std::string_view, uint32_t>>& fields,
                uint32_t& row, std::vector<Member>& members) {
    for (;;) {
        Member member;
        member.name = r.next();
        member.size = size;
        member.fields = fields;
        member.first = row;
        if (r.take("[")) {
            const int count = number(r.next());
            if (count <= 0 || !r.take("]")) return false;
            member.count = static_cast<uint32_t>(count);
        }
        row += member.size * member.count;
        if (member.name.empty() || row > kMaxRows) return false;
        members.push_back(member);
        if (r.take(";")) return true;
        if (!r.take(",")) return false;
    }
}

// The members of "cbuffer VSC ... { ... };". float4 is a row, float4x4 four; a struct holds float4s only. The reader
// is left after the block.
bool read_layout(Reader& r, std::vector<Member>& members, uint32_t& rows) {
    while (!r.done() && !(is(r.peek(), "cbuffer") && is(r.peek(1), "VSC"))) r.next();
    while (!r.done() && !is(r.peek(), "{")) r.next();
    if (!r.take("{")) return false;
    rows = 0;
    while (!r.take("}")) {
        std::string_view type = r.next();
        if (is(type, "struct")) {
            r.next();   // its name
            if (!r.take("{")) return false;
            std::vector<std::pair<std::string_view, uint32_t>> fields;
            uint32_t size = 0;
            while (!r.take("}")) {
                std::vector<Member> found;
                if (!r.take("float4") || !read_names(r, 1, {}, size, found)) return false;
                for (const Member& field : found) fields.emplace_back(field.name, field.first);
            }
            if (!read_names(r, size, fields, rows, members)) return false;
            continue;
        }
        if (is(type, "row_major")) type = r.next();
        const uint32_t size = is(type, "float4") ? 1 : is(type, "float4x4") ? 4 : 0;
        if (size == 0 || !read_names(r, size, {}, rows, members)) return false;
    }
    return r.take(";");
}

const Member* member_named(const std::vector<Member>& members, std::string_view name) {
    for (const Member& member : members)
        if (member.name == name) return &member;
    return nullptr;
}

// ---- what the code names --------------------------------------------------------------------------------------------

struct References {
    RowSet rows;
    std::vector<uint16_t> offsets;   // of Constant(offset + a0)
    int last = -1;                   // Constant's largest index
    int main = -1;                   // the token of main
};

// The rows the reference to `member` at the reader reads: an element by a literal index, else all of the member.
bool claim_reference(Reader& r, const Member& member, RowSet& rows) {
    if (is(r.peek(), "[")) {
        const int element = number(r.peek(1));
        if (element >= 0 && is(r.peek(2), "]")) {
            if (static_cast<uint32_t>(element) >= member.count) return false;
            r.at += 3;
            const uint32_t from = member.first + member.size * element;
            if (!member.fields.empty() && is(r.peek(), "."))
                for (const auto& field : member.fields)
                    if (field.first == r.peek(1)) {
                        rows.add(from + field.second);
                        return true;
                    }
            rows.add(from, member.size);
            return true;
        }
    }
    rows.add(member.first, member.size * member.count);
    return true;
}

// Every member the code after the block names. "float4 vN = defaults[N];", which the source writes for each attribute
// the vertices lack, counts only when vN is named again. False for a read through a0 written another way.
bool read_references(Reader& r, const std::vector<Member>& members, References& found) {
    uint32_t letters = 0;   // the first ones of the members' names: most names of the code are no member
    for (const Member& member : members) letters |= 1u << (member.name[0] & 31);
    int uses[16] = {};
    int default_row[16];
    std::fill(std::begin(default_row), std::end(default_row), -1);
    bool member_access = false;   // the token before is a "."
    while (!r.done()) {
        const std::string_view token = r.next();
        if (kind_of(token[0]) != kName) {
            member_access = token[0] == '.';
            continue;
        }
        if (is(token, "float4") && is(r.peek(), "Constant")) {
            // the helper itself: "... index > N) ? float4(0,0,0,0) : c[index]; }"
            while (!r.done() && !r.take("}")) {
                if (is(r.next(), ">")) found.last = number(r.peek());
            }
            member_access = false;
            continue;
        }
        if (member_access) {
            member_access = false;
            continue;
        }
        if (is(token, "main")) found.main = static_cast<int>(r.at - 1);
        const int input = register_number(token, 'v', 16);
        if (input >= 0) {
            uses[input]++;
            if (is(r.peek(), "=") && is(r.peek(1), "defaults") && is(r.peek(2), "[") && is(r.peek(4), "]") &&
                is(r.peek(5), ";")) {
                const Member* defaults = member_named(members, "defaults");
                const int element = number(r.peek(3));
                if (!defaults || element < 0 || static_cast<uint32_t>(element) >= defaults->count) return false;
                default_row[input] = static_cast<int>(defaults->first) + element;
                r.at += 6;
            }
            continue;
        }
        if (is(token, "Constant")) {
            if (!r.take("(")) return false;
            const int offset = number(r.next());
            if (offset < 0 || !r.take_all("+", "a0", ")")) return false;
            found.offsets.push_back(static_cast<uint16_t>(offset));
            continue;
        }
        if (!(letters >> (token[0] & 31) & 1)) continue;
        if (const Member* member = member_named(members, token))
            if (!claim_reference(r, *member, found.rows)) return false;
    }
    for (int input = 0; input < 16; input++)
        if (default_row[input] >= 0 && uses[input] > 1) found.rows.add(static_cast<uint32_t>(default_row[input]));
    std::sort(found.offsets.begin(), found.offsets.end());
    found.offsets.erase(std::unique(found.offsets.begin(), found.offsets.end()), found.offsets.end());
    return true;
}

// ---- where a0 comes from --------------------------------------------------------------------------------------------

// What one component of a register holds.
struct Value {
    enum Kind : uint8_t { kOther, kAttribute, kConstant, kScaled };
    Kind kind = kOther;
    uint8_t attribute = 0, component = 0;   // of kAttribute and kScaled
    uint16_t row = 0;                       // the constant's, of kConstant and kScaled
    uint8_t row_component = 0;
    bool negate = false;
};

struct Vector {
    Value lane[4];
};

int component_of(char letter) {
    const char* letters = "xyzw";
    const char* found = letter != 0 ? std::strchr(letters, letter) : nullptr;
    return found ? static_cast<int>(found - letters) : -1;
}

// Vertex programs run straight through, so one walk over the instructions follows every value.
class Address {
public:
    Address(Reader& r, ConstantPlan& plan, uint16_t attributes) : r_(r), plan_(plan), attributes_(attributes) {}

    // False when the source has a statement this does not read, or a0 is loaded with more than a plain input.
    bool walk() {
        while (!r_.done()) {
            if (is(r_.peek(), "{") && is(r_.peek(1), "float4") && is(r_.peek(2), "A") && is(r_.peek(3), "=")) {
                if (!instruction()) return false;
                continue;
            }
            // outside the instructions a0 is only declared
            if (r_.take_all("int", "a0", "=", "0", ";")) continue;
            const bool member_access = r_.at > 0 && is(r_.tokens[r_.at - 1], ".");
            const std::string_view token = r_.next();
            if (!member_access && (is(token, "a0") || is(token, "Constant"))) return false;
        }
        return true;
    }

private:
    bool operand(Vector& out) {
        if (!r_.take("(")) return false;
        const bool negate = r_.take("-");
        Vector source;
        const std::string_view base = r_.next();
        const int temp = register_number(base, 'r', 13), input = register_number(base, 'v', 16);
        if (temp >= 0) {
            source = temps_[temp];
        } else if (input >= 0) {
            for (int lane = 0; lane < 4; lane++) {
                source.lane[lane].kind = Value::kAttribute;
                source.lane[lane].attribute = static_cast<uint8_t>(input);
                source.lane[lane].component = static_cast<uint8_t>(lane);
            }
        } else if (is(base, "c")) {
            if (!r_.take("[")) return false;
            const int index = number(r_.next());
            if (index < 0 || index >= plan_.constants || !r_.take("]")) return false;
            for (int lane = 0; lane < 4; lane++) {
                source.lane[lane].kind = Value::kConstant;
                source.lane[lane].row = static_cast<uint16_t>(plan_.first_constant + index);
                source.lane[lane].row_component = static_cast<uint8_t>(lane);
            }
        } else if (is(base, "Constant")) {
            if (!r_.take("(") || number(r_.next()) < 0 || !r_.take_all("+", "a0", ")")) return false;
            if (!loaded_) plan_.zero_address = true;
        } else if (base != "float4" || !r_.take_all("(", "0", ",", "0", ",", "0", ",", "0", ")")) {
            return false;
        }
        if (!r_.take(".")) return false;
        const std::string_view swizzle = r_.next();
        if (swizzle.size() != 4 || !r_.take(")")) return false;
        for (int lane = 0; lane < 4; lane++) {
            const int from = component_of(swizzle[lane]);
            if (from < 0) return false;
            out.lane[lane] = source.lane[from];
            out.lane[lane].negate ^= negate;
        }
        return true;
    }

    // Whether the tokens from `from` to the reader are these.
    template <class... Words>
    bool read_since(size_t from, const Words&... words) const {
        if (r_.at - from != sizeof...(words)) return false;
        return (is(r_.tokens[from++], words) && ...);
    }

    static Vector product(const Vector& a, const Vector& b) {
        Vector out;
        for (int lane = 0; lane < 4; lane++) {
            const bool a_input = a.lane[lane].kind == Value::kAttribute;
            const Value& input = a_input ? a.lane[lane] : b.lane[lane];
            const Value& constant = a_input ? b.lane[lane] : a.lane[lane];
            if (input.kind != Value::kAttribute || constant.kind != Value::kConstant) continue;
            Value& value = out.lane[lane];
            value = input;
            value.kind = Value::kScaled;
            value.row = constant.row;
            value.row_component = constant.row_component;
            value.negate = input.negate != constant.negate;
        }
        return out;
    }

    // MOV a0: the address from A.x.
    bool load(const Value& value) {
        if (value.kind != Value::kAttribute && value.kind != Value::kScaled) return false;
        if (!(attributes_ >> value.attribute & 1)) return false;
        AddressSource source;
        source.slot = static_cast<uint8_t>(__builtin_popcount(attributes_ & ((1u << value.attribute) - 1)));
        source.component = value.component;
        source.negate = value.negate;
        source.scaled = value.kind == Value::kScaled;
        if (source.scaled) {
            const uint32_t at = value.row * kRowBytes + value.row_component * 4;
            if (plan_.scale_at != ConstantPlan::kNoScale && plan_.scale_at != at) return false;   // one scale a program
            plan_.scale_at = at;
        }
        if (std::find(plan_.sources.begin(), plan_.sources.end(), source) == plan_.sources.end())
            plan_.sources.push_back(source);
        plan_.columns |= 1ull << (source.slot * 4 + source.component);
        loaded_ = true;
        return true;
    }

    bool instruction() {
        Vector a, b, c, m, l;
        if (!r_.take_all("{", "float4", "A", "=") || !operand(a) || !r_.take_all(",", "B", "=") || !operand(b) ||
            !r_.take_all(",", "C", "=") || !operand(c) || !r_.take(";"))
            return false;
        while (!r_.take("}")) {
            if (r_.take("float4")) {
                const std::string_view name = r_.next();
                if (!r_.take("=")) return false;
                const size_t value = r_.at;
                while (!r_.done() && !is(r_.peek(), ";")) r_.at++;
                if (is(name, "M")) {
                    if (read_since(value, "A")) m = a;
                    else if (read_since(value, "Mul", "(", "A", ",", "B", ")")) m = product(a, b);
                } else if (is(name, "L")) {
                    if (read_since(value, "C")) l = c;
                } else {
                    return false;
                }
                if (!r_.take(";")) return false;
                continue;
            }
            if (r_.take("a0")) {
                if (!r_.take_all("=", "(", "int", ")", "floor", "(", "A", ".", "x", "+", "0", ".", "001", ")", ";"))
                    return false;
                if (!load(a.lane[0])) return false;
                continue;
            }
            // "rN.mask = M.mask;", or an output register, which the address cannot come from
            const std::string_view target = r_.next();
            if (!r_.take(".")) return false;
            const std::string_view mask = r_.next();
            if (!r_.take("=")) return false;
            const std::string_view unit = r_.next();
            if ((!is(unit, "M") && !is(unit, "L")) || !r_.take(".") || r_.next() != mask || !r_.take(";")) return false;
            const int temp = register_number(target, 'r', 13);
            if (temp < 0) {
                if (target.empty() || target[0] != 'o') return false;
                continue;
            }
            for (const char letter : mask) {
                const int lane = component_of(letter);
                if (lane < 0) return false;
                temps_[temp].lane[lane] = is(unit, "M") ? m.lane[lane] : l.lane[lane];
            }
        }
        return true;
    }

    Reader& r_;
    ConstantPlan& plan_;
    const uint16_t attributes_;
    Vector temps_[13];
    bool loaded_ = false;   // a0 has been loaded
};

}  // namespace

RowsMode rows_mode_named(const char* name) {
    if (name == nullptr) return RowsMode::kMesh;
    if (std::strcmp(name, "all") == 0) return RowsMode::kAll;
    if (std::strcmp(name, "check") == 0) return RowsMode::kCheck;
    return RowsMode::kMesh;
}

ConstantPlan constant_plan(std::string_view source, uint16_t attributes) {
    const std::vector<std::string_view> tokens = tokens_of(source);
    Reader r{tokens};
    std::vector<Member> members;
    uint32_t rows = 0;
    References found;
    if (!read_layout(r, members, rows) || !read_references(r, members, found) || found.main < 0) return {};

    ConstantPlan plan;
    plan.known = true;
    plan.rows = rows;
    plan.fixed = found.rows;
    plan.claim = found.rows;
    plan.claim_spans = row_spans(plan.claim);
    if (found.offsets.empty()) return plan;

    const Member* c = member_named(members, "c");
    if (!c || c->size != 1 || found.last != static_cast<int>(c->count) - 1) return {};
    plan.relative = true;
    plan.first_constant = static_cast<uint16_t>(c->first);
    plan.constants = static_cast<uint16_t>(c->count);
    plan.offsets = found.offsets;
    plan.claim.add(c->first, c->count);
    plan.claim_spans = row_spans(plan.claim);

    ConstantPlan narrowed = plan;
    Reader body{tokens, static_cast<size_t>(found.main)};
    if (!Address(body, narrowed, attributes).walk() || narrowed.sources.empty()) return plan;
    narrowed.narrow = true;
    return narrowed;
}

std::vector<AddressColumn> address_columns(const float* vertices, uint32_t stride, uint32_t count, uint64_t wanted) {
    std::vector<AddressColumn> columns;
    const uint32_t floats = stride / sizeof(float);
    for (; wanted != 0; wanted &= wanted - 1) {
        const uint32_t column = static_cast<uint32_t>(__builtin_ctzll(wanted));
        if ((column / 4 + 1) * 4 > floats) continue;
        AddressColumn found;
        found.column = static_cast<uint8_t>(column);
        uint32_t values[kMaxAddressValues];   // the bits of found.values
        uint32_t distinct = 0, last = 0;
        bool usable = true;
        const float* at = vertices + column;
        for (uint32_t vertex = 0; vertex < count && usable; vertex++, at += floats) {
            uint32_t bits;
            std::memcpy(&bits, at, sizeof bits);
            if (distinct != 0 && values[last] == bits) continue;
            for (last = 0; last < distinct && values[last] != bits; last++) {}
            if (last < distinct) continue;
            if (distinct == kMaxAddressValues || *at != *at) {
                usable = false;
                break;
            }
            values[distinct++] = bits;
            found.values.push_back(*at);
        }
        if (usable) columns.push_back(std::move(found));
    }
    return columns;
}

bool address_rows(const ConstantPlan& plan, const std::vector<AddressColumn>& columns, float scale, RowSet& rows) {
    if (!plan.narrow) return false;
    // The translation's clamp of the address (translate.py rule_relative_reads), when its range is not empty.
    const int last = plan.constants - 1;
    const int low = -static_cast<int>(plan.offsets.front()), high = last - static_cast<int>(plan.offsets.back());
    RowSet found = plan.fixed;
    const auto reach = [&](int address) {
        const int clamped = address < low ? low : address > high ? high : address;
        for (const int offset : plan.offsets) {
            if (low <= high) found.add(static_cast<uint32_t>(plan.first_constant + offset + clamped));
            // and unclamped, where it is in range: Jet2's own run, and a translation that kept its check
            const int index = offset + address;
            if (index >= 0 && index <= last) found.add(static_cast<uint32_t>(plan.first_constant + index));
        }
    };
    if (plan.zero_address) reach(0);
    for (const AddressSource& source : plan.sources) {
        const auto column = std::find_if(columns.begin(), columns.end(), [&source](const AddressColumn& one) {
            return one.column == source.slot * 4 + source.component;
        });
        if (column == columns.end()) return false;
        for (const float value : column->values) {
            // a0 = (int)floor(A.x + 0.001); Mul gives 0 when either side is 0 (the values are no NaN)
            double x = value;
            if (source.scaled) x = value == 0 || scale == 0 ? 0 : x * static_cast<double>(scale);
            if (source.negate) x = -x;
            if (!(std::fabs(x) <= 4096)) return false;
            // the GPU's product and sum round differently by a little: both sides of an integer within that
            const double margin = std::fabs(x) * 0x1p-20 + 0x1p-12;
            const int from = static_cast<int>(std::floor(x + 0.001 - margin));
            const int to = static_cast<int>(std::floor(x + 0.001 + margin));
            for (int address = from; address <= to; address++) reach(address);
        }
    }
    rows = found;
    return true;
}

}  // namespace jet2::gxm
