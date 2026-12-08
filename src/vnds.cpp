#include "vnds.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

namespace vnds {
namespace {

std::string trim(const std::string& s)
{
	size_t a = 0, b = s.size();
	while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) a++;
	while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
	return s.substr(a, b - a);
}

bool startsWith(const std::string& s, const char* p)
{
	for (size_t i = 0; p[i]; i++) if (i >= s.size() || s[i] != p[i]) return false;
	return true;
}

std::vector<std::string> splitWs(const std::string& s, int limit)
{
	std::vector<std::string> out;
	size_t i = 0;
	while (i < s.size() && (limit <= 0 || static_cast<int>(out.size()) < limit - 1)) {
		while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++;
		if (i >= s.size()) break;
		size_t j = i;
		while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) j++;
		out.push_back(s.substr(i, j - i));
		i = j;
	}
	while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++;
	if (i < s.size() && (limit <= 0 || static_cast<int>(out.size()) == limit - 1))
		out.push_back(s.substr(i));
	return out;
}

int toInt(const std::string& s, int fallback)
{
	if (s.empty()) return fallback;
	char* end = nullptr;
	long v = std::strtol(s.c_str(), &end, 10);
	if (end == s.c_str() || *end) return fallback;
	return static_cast<int>(v);
}

bool isInt(const std::string& s, int* out)
{
	if (s.empty()) return false;
	char* end = nullptr;
	long v = std::strtol(s.c_str(), &end, 10);
	if (end == s.c_str() || *end) return false;
	*out = static_cast<int>(v);
	return true;
}

std::string unquote(std::string s)
{
	if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
		return s.substr(1, s.size() - 2);
	return s;
}

const std::string* findPair(const std::vector<std::pair<std::string, std::string>>& m, const std::string& k)
{
	for (auto& p : m) if (p.first == k) return &p.second;
	return nullptr;
}

void putPair(std::vector<std::pair<std::string, std::string>>& m, const std::string& k, const std::string& v)
{
	for (auto& p : m) if (p.first == k) { p.second = v; return; }
	m.push_back({k, v});
}

std::vector<std::string> readLines(const std::string& path)
{
	std::ifstream in(path);
	std::vector<std::string> lines;
	if (!in) return lines;
	std::string line;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		lines.push_back(line);
	}
	if (!lines.empty() && lines[0].size() >= 3 &&
		static_cast<unsigned char>(lines[0][0]) == 0xEF &&
		static_cast<unsigned char>(lines[0][1]) == 0xBB &&
		static_cast<unsigned char>(lines[0][2]) == 0xBF)
		lines[0] = lines[0].substr(3);
	return lines;
}

int labelAt(const std::vector<std::pair<std::string, int>>& labels, const std::string& name)
{
	for (auto& p : labels) if (p.first == name) return p.second;
	return -1;
}

} // namespace

Novel::Novel(std::string root) : root_(std::move(root))
{
	std::ifstream ini(root_ + "/img.ini");
	std::string line;
	while (std::getline(ini, line)) {
		auto eq = line.find('=');
		if (eq == std::string::npos) continue;
		auto key = trim(line.substr(0, eq));
		int n = toInt(trim(line.substr(eq + 1)), -1);
		if (n <= 0) continue;
		if (key == "width") view_.sceneW = n;
		if (key == "height") view_.sceneH = n;
	}
}

void Novel::seed(unsigned value) { rng_ = value ? value : 1; }

std::string Novel::var(const std::string& name) const { return lookup(name); }

std::string Novel::lookup(const std::string& name) const
{
	if (auto* v = findPair(vars_, name)) return *v;
	if (auto* v = findPair(globals_, name)) return *v;
	return "0";
}

std::string Novel::resolveBare(const std::string& token) const
{
	if (auto* v = findPair(vars_, token)) return *v;
	if (auto* v = findPair(globals_, token)) return *v;
	return token;
}

std::string Novel::substitute(const std::string& text) const
{
	std::string out;
	for (size_t i = 0; i < text.size();) {
		if (text[i] != '$') { out.push_back(text[i++]); continue; }
		size_t j = i + 1;
		bool braced = j < text.size() && text[j] == '{';
		if (braced) j++;
		size_t b = j;
		while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_')) j++;
		if (j == b || (braced && (j >= text.size() || text[j] != '}'))) {
			out.push_back(text[i++]);
			continue;
		}
		out += lookup(text.substr(b, j - b));
		i = braced ? j + 1 : j;
	}
	return out;
}

std::string Novel::assetPath(const std::string& sub, const std::string& file)
{
	if (file.empty() || file == "~") return "";
	if (file.find("..") != std::string::npos) return "";
	return sub + "/" + file;
}

void Novel::clearPage()
{
	view_.speaker.clear();
	view_.lines.clear();
}

bool Novel::loadFile(const std::string& name)
{
	std::string file = name;
	auto lines = readLines(root_ + "/script/" + file);
	bool scr = file.size() >= 4 && file.substr(file.size() - 4) == ".scr";
	if (lines.empty() && !scr) {
		file += ".scr";
		lines = readLines(root_ + "/script/" + file);
	}
	file_ = file;
	lines_ = std::move(lines);
	pc_ = 0;
	rebuildLabels();
	return !lines_.empty();
}

void Novel::rebuildLabels()
{
	labels_.clear();
	for (int i = 0; i < static_cast<int>(lines_.size()); i++) {
		auto t = trim(lines_[i]);
		if (startsWith(t, "label ") || startsWith(t, "label\t")) {
			auto name = trim(t.substr(5));
			if (!name.empty()) labels_.push_back({name, i});
		}
	}
}

bool Novel::start(const std::string& script)
{
	view_.background.clear();
	view_.sprites.clear();
	clearPage();
	view_.choices.clear();
	view_.backlog.clear();
	view_.music.clear();
	view_.sound.clear();
	view_.waitingTap = view_.waitingChoice = view_.waitingDelay = view_.finished = false;
	vars_.clear();
	steps_ = 0;
	if (!loadFile(script)) {
		view_.finished = true;
		return false;
	}
	runUntilWait();
	return true;
}

void Novel::runUntilWait()
{
	while (!view_.waitingTap && !view_.waitingChoice && !view_.waitingDelay && !view_.finished) {
		if (++steps_ > 100000) { view_.finished = true; return; }
		if (pc_ >= static_cast<int>(lines_.size())) { view_.finished = true; return; }
		auto raw = trim(lines_[pc_++]);
		if (raw.empty() || raw[0] == '#') continue;
		auto sp = raw.find_first_of(" \t");
		auto cmd = sp == std::string::npos ? raw : raw.substr(0, sp);
		auto rest = sp == std::string::npos ? std::string() : trim(raw.substr(sp + 1));
		if (cmd == "text") handleText(rest);
		else if (cmd == "bgload") handleBgload(rest);
		else if (cmd == "setimg") handleSetimg(rest);
		else if (cmd == "sound") handleSound(rest);
		else if (cmd == "music") handleMusic(rest);
		else if (cmd == "setvar") applyVar(false, rest);
		else if (cmd == "gsetvar") applyVar(true, rest);
		else if (cmd == "random") handleRandom(rest);
		else if (cmd == "delay") handleDelay(rest);
		else if (cmd == "choice") handleChoice(rest);
		else if (cmd == "if") { if (!evalIf(rest)) skipToFi(); }
		else if (cmd == "fi" || cmd == "label") {}
		else if (cmd == "goto") {
			auto target = substitute(rest);
			int at = labelAt(labels_, target);
			if (at >= 0) pc_ = at;
		}
		else if (cmd == "jump") handleJump(rest);
		else if (cmd == "cleartext") clearPage();
		else if (cmd == "endscript") { view_.finished = true; return; }
	}
}

void Novel::handleText(const std::string& restIn)
{
	if (restIn == "~") { clearPage(); return; }
	if (restIn == "!") { view_.waitingTap = true; return; }
	auto rest = substitute(restIn);
	if (!rest.empty() && rest[0] == '@') {
		auto content = rest.substr(1);
		auto trimmed = trim(content);
		if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']')
			view_.speaker = trim(trimmed.substr(1, trimmed.size() - 2));
		else if (!content.empty())
			view_.lines.push_back(content);
		return;
	}
	view_.lines.push_back(rest);
	view_.backlog.push_back(view_.speaker.empty() ? rest : view_.speaker + "：" + rest);
	view_.waitingTap = true;
	view_.choices.clear();
}

void Novel::handleBgload(const std::string& restIn)
{
	auto rest = substitute(restIn);
	auto tok = splitWs(rest, 2);
	if (tok.empty()) return;
	view_.sprites.clear();
	view_.background = tok[0] == "~" ? "" : assetPath("background", tok[0]);
}

void Novel::handleSetimg(const std::string& restIn)
{
	auto rest = substitute(restIn);
	auto tok = splitWs(rest, 3);
	if (tok.empty() || tok[0] == "~") return;
	Sprite s;
	s.file = assetPath("foreground", tok[0]);
	s.x = tok.size() > 1 ? toInt(tok[1], 0) : 0;
	s.y = tok.size() > 2 ? toInt(tok[2], 0) : 0;
	view_.sprites.push_back(s);
}

void Novel::handleSound(const std::string& restIn)
{
	auto rest = substitute(restIn);
	auto tok = splitWs(rest, 2);
	if (tok.empty() || tok[0] == "~") { view_.sound.clear(); view_.soundTimes = 0; return; }
	view_.sound = assetPath("sound", tok[0]);
	view_.soundTimes = tok.size() > 1 ? toInt(tok[1], 1) : 1;
}

void Novel::handleMusic(const std::string& restIn)
{
	auto rest = substitute(restIn);
	auto tok = splitWs(rest, 1);
	if (tok.empty() || tok[0] == "~") view_.music.clear();
	else view_.music = assetPath("sound", tok[0]);
}

void Novel::handleChoice(const std::string& restIn)
{
	auto rest = substitute(restIn);
	view_.choices.clear();
	std::string cur;
	for (char c : rest) {
		if (c == '|') { view_.choices.push_back(trim(cur)); cur.clear(); }
		else cur.push_back(c);
	}
	view_.choices.push_back(trim(cur));
	view_.choiceIndex = 0;
	view_.waitingChoice = true;
}

void Novel::handleRandom(const std::string& rest)
{
	auto tok = splitWs(rest, 3);
	if (tok.size() < 3) return;
	int lo = toInt(tok[1], 0), hi = toInt(tok[2], 0);
	if (hi < lo) std::swap(lo, hi);
	rng_ = rng_ * 1664525u + 1013904223u;
	int span = hi - lo + 1;
	int n = lo + static_cast<int>(rng_ % static_cast<unsigned>(span));
	putPair(vars_, tok[0], std::to_string(n));
}

void Novel::handleDelay(const std::string& rest)
{
	int frames = toInt(trim(rest), 0);
	if (frames <= 0) return;
	view_.delayFrames = frames;
	view_.waitingDelay = true;
}

void Novel::handleJump(const std::string& restIn)
{
	auto rest = substitute(restIn);
	auto tok = splitWs(rest, 2);
	if (tok.empty()) return;
	loadFile(tok[0]);
	if (tok.size() > 1) {
		int at = labelAt(labels_, tok[1]);
		if (at >= 0) pc_ = at;
	}
}

void Novel::applyVar(bool global, const std::string& rest)
{
	auto tok = splitWs(rest, 3);
	if (tok.size() < 3) return;
	auto& table = global ? globals_ : vars_;
	auto value = unquote(resolveBare(tok[2]));
	value = substitute(value);
	if (tok[1] == "=") {
		putPair(table, tok[0], value);
		return;
	}
	if (tok[1] != "+" && tok[1] != "-") return;
	int cur = 0, delta = 0;
	isInt(lookup(tok[0]), &cur);
	isInt(value, &delta);
	putPair(table, tok[0], std::to_string(tok[1] == "+" ? cur + delta : cur - delta));
}

bool Novel::evalIf(const std::string& rest)
{
	auto tok = splitWs(rest, 3);
	if (tok.size() < 3) return false;
	auto actual = lookup(tok[0]);
	auto expect = resolveBare(tok[2]);
	int ai = 0, ei = 0;
	int cmp;
	if (isInt(actual, &ai) && isInt(expect, &ei)) cmp = (ai > ei) - (ai < ei);
	else cmp = actual.compare(expect);
	const auto& op = tok[1];
	if (op == "==") return cmp == 0;
	if (op == "!=") return cmp != 0;
	if (op == ">") return cmp > 0;
	if (op == "<") return cmp < 0;
	if (op == ">=") return cmp >= 0;
	if (op == "<=") return cmp <= 0;
	return false;
}

void Novel::skipToFi()
{
	int depth = 1;
	while (pc_ < static_cast<int>(lines_.size())) {
		auto t = trim(lines_[pc_++]);
		if (startsWith(t, "if ") || t == "if") depth++;
		else if (t == "fi") {
			if (--depth == 0) return;
		}
	}
}

bool Novel::advance()
{
	if (view_.finished || view_.waitingChoice || view_.waitingDelay || !view_.waitingTap) return false;
	view_.waitingTap = false;
	runUntilWait();
	return true;
}

bool Novel::choose(int index)
{
	if (!view_.waitingChoice || index < 0 || index >= static_cast<int>(view_.choices.size())) return false;
	putPair(vars_, "selected", std::to_string(index + 1));
	view_.choiceIndex = index;
	view_.choices.clear();
	view_.waitingChoice = false;
	runUntilWait();
	return true;
}

bool Novel::moveChoice(int delta)
{
	if (!view_.waitingChoice || view_.choices.empty()) return false;
	int n = static_cast<int>(view_.choices.size());
	view_.choiceIndex = (view_.choiceIndex + delta % n + n) % n;
	return true;
}

void Novel::finishDelay()
{
	if (!view_.waitingDelay) return;
	view_.waitingDelay = false;
	view_.delayFrames = 0;
	runUntilWait();
}

bool Novel::save(const std::string& path) const
{
	std::ofstream out(path);
	if (!out) return false;
	out << "vnds-save 1\n";
	out << "file " << file_ << "\n";
	out << "pc " << pc_ << "\n";
	out << "scene " << view_.sceneW << " " << view_.sceneH << "\n";
	out << "background " << view_.background << "\n";
	for (auto& s : view_.sprites) out << "sprite " << s.x << " " << s.y << " " << s.file << "\n";
	out << "speaker " << view_.speaker << "\n";
	for (auto& line : view_.lines) out << "line " << line << "\n";
	for (auto& c : view_.choices) out << "choice " << c << "\n";
	out << "choiceIndex " << view_.choiceIndex << "\n";
	out << "music " << view_.music << "\n";
	out << "sound " << view_.sound << "\n";
	out << "soundTimes " << view_.soundTimes << "\n";
	out << "wait " << (view_.waitingTap ? "tap" : view_.waitingChoice ? "choice" : view_.waitingDelay ? "delay" : view_.finished ? "done" : "run") << "\n";
	out << "delay " << view_.delayFrames << "\n";
	for (auto& p : vars_) out << "var " << p.first << "=" << p.second << "\n";
	for (auto& p : globals_) out << "gvar " << p.first << "=" << p.second << "\n";
	return true;
}

bool Novel::load(const std::string& path)
{
	std::ifstream in(path);
	if (!in) return false;
	std::string magic, ver;
	in >> magic >> ver;
	if (magic != "vnds-save" || ver != "1") return false;
	std::string line;
	std::getline(in, line);
	view_ = View();
	vars_.clear();
	globals_.clear();
	view_.lines.clear();
	view_.choices.clear();
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		auto sp = line.find(' ');
		auto key = sp == std::string::npos ? line : line.substr(0, sp);
		auto rest = sp == std::string::npos ? std::string() : line.substr(sp + 1);
		if (key == "file") file_ = rest;
		else if (key == "pc") pc_ = toInt(rest, 0);
		else if (key == "scene") {
			auto t = splitWs(rest, 2);
			if (t.size() == 2) { view_.sceneW = toInt(t[0], 800); view_.sceneH = toInt(t[1], 600); }
		}
		else if (key == "background") view_.background = rest;
		else if (key == "sprite") {
			auto t = splitWs(rest, 3);
			if (t.size() == 3) view_.sprites.push_back({t[2], toInt(t[0], 0), toInt(t[1], 0)});
		}
		else if (key == "speaker") view_.speaker = rest;
		else if (key == "line") view_.lines.push_back(rest);
		else if (key == "choice") view_.choices.push_back(rest);
		else if (key == "choiceIndex") view_.choiceIndex = toInt(rest, 0);
		else if (key == "music") view_.music = rest;
		else if (key == "sound") view_.sound = rest;
		else if (key == "soundTimes") view_.soundTimes = toInt(rest, 0);
		else if (key == "wait") {
			view_.waitingTap = rest == "tap";
			view_.waitingChoice = rest == "choice";
			view_.waitingDelay = rest == "delay";
			view_.finished = rest == "done";
		}
		else if (key == "delay") view_.delayFrames = toInt(rest, 0);
		else if (key == "var" || key == "gvar") {
			auto eq = rest.find('=');
			if (eq == std::string::npos) continue;
			putPair(key == "var" ? vars_ : globals_, rest.substr(0, eq), rest.substr(eq + 1));
		}
	}
	lines_ = readLines(root_ + "/script/" + file_);
	rebuildLabels();
	return true;
}

} // namespace vnds
