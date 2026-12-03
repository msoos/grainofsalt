#include "cipherfile.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

using std::to_string;

namespace {

struct Where {
    const string& path;
    uint line;
    [[noreturn]] void fail(const string& msg) const {
        throw path + ":" + to_string(line) + ": " + msg;
    }
};

struct Line {
    uint num;
    string text;
};

string trim(const string& s)
{
    const size_t b = s.find_first_not_of(" \t\r");
    if (b == string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r") - b + 1);
}

vector<string> split(const string& s, const char sep)
{
    vector<string> out;
    std::stringstream ss(s);
    string item;
    while (std::getline(ss, item, sep)) out.push_back(trim(item));
    if (!s.empty() && s.back() == sep) out.push_back("");  // getline drops a trailing empty item
    return out;
}

bool to_uint(const string& s, uint& val)
{
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    return !s.empty() && ec == std::errc{} && ptr == s.data() + s.size();
}

uint get_uint(const Where& w, const string& s, const string& key)
{
    uint val;
    if (!to_uint(s, val)) w.fail("'" + key + "' must be a non-negative integer, not '" + s + "'");
    return val;
}

vector<uint> get_uint_list(const Where& w, const string& s, const string& key)
{
    vector<uint> out;
    if (s.empty()) return out;
    for (const auto& item : split(s, ',')) out.push_back(get_uint(w, item, key));
    return out;
}

// "srX-N" -> (X, N)
bool parse_sr_var(const string& tok, uint& sr, uint& index)
{
    if (tok.compare(0, 2, "sr") != 0) return false;
    const size_t dash = tok.find('-');
    if (dash == string::npos) return false;
    return to_uint(tok.substr(2, dash - 2), sr) && to_uint(tok.substr(dash + 1), index);
}

// "srX-A...B, srY-C" -> per-SR lists of positions
vector<vector<uint> > get_positions(const Where& w, const string& s, const string& key, const vector<uint>& sr_size)
{
    vector<vector<uint> > out(sr_size.size());
    if (s.empty()) return out;
    for (const auto& item : split(s, ',')) {
        const size_t dots = item.find("...");
        uint sr, from, to;
        bool ok;
        if (dots == string::npos) {
            ok = parse_sr_var(item, sr, from);
            to = from;
        } else {
            ok = parse_sr_var(item.substr(0, dots), sr, from) && to_uint(item.substr(dots + 3), to);
        }
        if (!ok) w.fail("'" + key + "' items must look like srX-A...B or srX-A, not '" + item + "'");
        if (sr >= sr_size.size()) w.fail("'" + key + "' refers to sr" + to_string(sr) + ", which does not exist");
        if (from > to || to >= sr_size[sr])
            w.fail("'" + key + "' has an invalid range for sr" + to_string(sr) + " (size " + to_string(sr_size[sr]) + "): '" + item + "'");
        for (uint v = from; v <= to; v++) out[sr].push_back(v);
    }
    return out;
}

void check_dont_clash(const Where& w, const vector<vector<uint> >& a, const string& a_name,
                      const vector<vector<uint> >& b, const string& b_name)
{
    for (uint sr = 0; sr < a.size(); sr++)
        for (const auto& v : a[sr])
            if (std::find(b[sr].begin(), b[sr].end(), v) != b[sr].end())
                w.fail("'" + a_name + "' and '" + b_name + "' both contain sr" + to_string(sr) + "-" + to_string(v));
}

CipherFunction parse_function(const string& path, const string& section, const vector<Line>& lines, const CipherFile& c)
{
    CipherFunction f;
    for (const auto& l : lines) {
        const Where w{path, l.num};
        std::istringstream ss(l.text);
        vector<CipherVar> mono;
        string tok;
        bool constant = false;
        while (ss >> tok) {
            uint which, index;
            if (tok == "x") {
                constant = true;
            } else if (parse_sr_var(tok, which, index)) {
                if (which >= c.sr_size.size()) w.fail("sr" + to_string(which) + " does not exist");
                if (index >= c.sr_size[which])
                    w.fail(tok + " is out of range: sr" + to_string(which) + " has size " + to_string(c.sr_size[which]));
                mono.push_back(CipherVar{false, which, index});
            } else if (tok[0] == 'f' && to_uint(tok.substr(1), which)) {
                if (which >= c.filters) w.fail(tok + " does not exist: 'filters' is " + to_string(c.filters));
                mono.push_back(CipherVar{true, which, 0});
            } else {
                w.fail("bad variable '" + tok + "': expected srX-N, fX, or x (the constant 1) alone on a line");
            }
        }
        if (constant && !mono.empty()) w.fail("x (the constant 1) must be alone on its line");
        if (constant) f.inverted ^= true;
        else f.monomials.push_back(mono);
    }
    if (f.monomials.empty() && !f.inverted)
        throw path + ": section [" + section + "] is empty";
    return f;
}

}

CipherFile read_cipher_file(const string& path)
{
    std::ifstream file(path);
    if (!file) throw "Cannot open cipher file '" + path + "'";

    CipherFile c;
    c.name = std::filesystem::path(path).stem().string();

    std::map<string, Line> header, defaults;
    std::map<string, std::pair<uint, vector<Line> > > sections;
    string section;
    string raw;
    for (uint num = 1; std::getline(file, raw); num++) {
        const Where w{path, num};
        const string text = trim(raw.substr(0, raw.find('#')));
        if (text.empty()) continue;
        if (text[0] == '[') {
            if (text.back() != ']') w.fail("section header must look like [name]");
            section = trim(text.substr(1, text.size() - 2));
            if (section == "defaults") continue;
            if (sections.count(section)) w.fail("section [" + section + "] appears twice");
            sections[section].first = num;
            continue;
        }
        if (section.empty() || section == "defaults") {
            const size_t eq = text.find('=');
            if (eq == string::npos) w.fail("expected 'key = value'");
            const string key = trim(text.substr(0, eq));
            auto& m = section.empty() ? header : defaults;
            if (m.count(key)) w.fail("'" + key + "' is set twice");
            m[key] = Line{num, trim(text.substr(eq + 1))};
            continue;
        }
        sections[section].second.push_back(Line{num, text});
    }

    static const std::set<string> header_keys = {"label", "sr_size", "filters", "init_clock",
        "linearizable_sr_during_init", "linearizable_sr_during_norm", "tweakable", "one_out", "zero_out"};
    for (const auto& [key, l] : header)
        if (!header_keys.count(key)) Where{path, l.num}.fail("unknown setting '" + key + "'");
    for (const auto& [key, l] : defaults)
        if (key != "outputs" && key != "karnaugh" && key != "help_bits" && key != "init") Where{path, l.num}.fail("unknown setting '" + key + "' in [defaults]");

    auto value = [&](const string& key) { return header.count(key) ? header[key].text : string(); };
    auto where = [&](const string& key) { return Where{path, header.count(key) ? header[key].num : 0}; };

    if (!header.count("sr_size")) throw path + ": 'sr_size' is missing";
    c.label = value("label");
    c.sr_size = get_uint_list(where("sr_size"), value("sr_size"), "sr_size");
    if (c.sr_size.empty() || std::count(c.sr_size.begin(), c.sr_size.end(), 0u))
        where("sr_size").fail("'sr_size' must list the size of each shift register, all non-zero");
    const uint sr_num = c.sr_size.size();
    if (header.count("filters")) c.filters = get_uint(where("filters"), value("filters"), "filters");
    if (header.count("init_clock")) c.init_clock = get_uint(where("init_clock"), value("init_clock"), "init_clock");

    for (const auto* key : {"linearizable_sr_during_init", "linearizable_sr_during_norm"}) {
        auto& list = string(key) == "linearizable_sr_during_init" ? c.linearizable_sr_during_init : c.linearizable_sr_during_norm;
        list = get_uint_list(where(key), value(key), key);
        for (const auto& sr : list)
            if (sr >= sr_num) where(key).fail(string("'") + key + "' refers to SR " + to_string(sr) + ", which does not exist. SRs are numbered from 0");
    }

    c.tweakable = get_positions(where("tweakable"), value("tweakable"), "tweakable", c.sr_size);
    c.one_out = get_positions(where("one_out"), value("one_out"), "one_out", c.sr_size);
    c.zero_out = get_positions(where("zero_out"), value("zero_out"), "zero_out", c.sr_size);
    check_dont_clash(where("one_out"), c.one_out, "one_out", c.zero_out, "zero_out");
    check_dont_clash(where("one_out"), c.one_out, "one_out", c.tweakable, "tweakable");
    check_dont_clash(where("zero_out"), c.zero_out, "zero_out", c.tweakable, "tweakable");

    if (defaults.count("outputs")) {
        c.default_outputs = get_uint(Where{path, defaults["outputs"].num}, defaults["outputs"].text, "outputs");
        if (*c.default_outputs == 0) Where{path, defaults["outputs"].num}.fail("'outputs' must be positive");
    }
    if (defaults.count("karnaugh"))
        c.default_karnaugh = get_uint(Where{path, defaults["karnaugh"].num}, defaults["karnaugh"].text, "karnaugh");
    if (defaults.count("help_bits"))
        c.default_help_bits = get_uint(Where{path, defaults["help_bits"].num}, defaults["help_bits"].text, "help_bits");
    if (defaults.count("init")) {
        const Line& l = defaults["init"];
        if (l.text != "yes" && l.text != "no") Where{path, l.num}.fail("'init' must be yes or no, not '" + l.text + "'");
        c.default_init = l.text == "yes";
    }

    std::set<string> expected = {"output"};
    for (uint i = 0; i < c.filters; i++) expected.insert("f" + to_string(i));
    for (uint i = 0; i < sr_num; i++) {
        expected.insert("sr" + to_string(i) + ".feedback");
        if (c.init_clock > 0) expected.insert("sr" + to_string(i) + ".feedback_init");
    }
    for (const auto& [name, s] : sections)
        if (!expected.count(name)) {
            string msg = "unexpected section [" + name + "]";
            if (name.size() > 14 && name.compare(name.size() - 14, 14, ".feedback_init") == 0)
                msg += ": feedback_init is only used when init_clock > 0";
            Where{path, s.first}.fail(msg);
        }
    for (const auto& name : expected)
        if (!sections.count(name)) throw path + ": section [" + name + "] is missing";

    auto func = [&](const string& name) { return parse_function(path, name, sections[name].second, c); };
    c.output = func("output");
    for (uint i = 0; i < c.filters; i++) c.filter.push_back(func("f" + to_string(i)));
    for (uint i = 0; i < sr_num; i++) {
        c.feedback.push_back(func("sr" + to_string(i) + ".feedback"));
        if (c.init_clock > 0) c.feedback_init.push_back(func("sr" + to_string(i) + ".feedback_init"));
    }
    return c;
}
