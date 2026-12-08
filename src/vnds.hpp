#pragma once

#include <string>
#include <vector>

// A VNDS novel player. The picture (background and sprites) and the dialogue
// are kept apart so a display can put them on two screens. Command behavior
// follows the VNDS script subset used by the dual-screen Android reader:
// text, bgload, setimg, sound, music, setvar, gsetvar, random, delay, choice,
// if/fi, label, goto, jump, cleartext, endscript.

namespace vnds {

struct Sprite {
	std::string file;
	int x = 0;
	int y = 0;
};

struct View {
	int sceneW = 800;
	int sceneH = 600;
	std::string background;
	std::vector<Sprite> sprites;
	std::string speaker;
	std::vector<std::string> lines;
	std::vector<std::string> backlog;
	std::vector<std::string> choices;
	int choiceIndex = 0;
	std::string music;
	std::string sound;
	int soundTimes = 0;
	int delayFrames = 0;
	bool waitingTap = false;
	bool waitingChoice = false;
	bool waitingDelay = false;
	bool finished = false;
};

class Novel {
public:
	explicit Novel(std::string root);

	bool start(const std::string& script = "main.scr");
	bool advance();
	bool choose(int index);
	bool moveChoice(int delta);
	void finishDelay();

	bool save(const std::string& path) const;
	bool load(const std::string& path);

	const View& view() const { return view_; }
	std::string var(const std::string& name) const;
	const std::string& scriptFile() const { return file_; }
	const std::string& root() const { return root_; }

	void seed(unsigned value);

private:
	void runUntilWait();
	bool loadFile(const std::string& name);
	void rebuildLabels();
	void handleText(const std::string& rest);
	void handleBgload(const std::string& rest);
	void handleSetimg(const std::string& rest);
	void handleSound(const std::string& rest);
	void handleMusic(const std::string& rest);
	void handleChoice(const std::string& rest);
	void handleRandom(const std::string& rest);
	void handleDelay(const std::string& rest);
	void handleJump(const std::string& rest);
	void applyVar(bool global, const std::string& rest);
	bool evalIf(const std::string& rest);
	void skipToFi();
	void clearPage();
	std::string substitute(const std::string& text) const;
	std::string lookup(const std::string& name) const;
	std::string resolveBare(const std::string& token) const;
	static std::string assetPath(const std::string& sub, const std::string& file);

	std::string root_;
	std::string file_;
	std::vector<std::string> lines_;
	std::vector<std::pair<std::string, int>> labels_;
	int pc_ = 0;
	View view_;
	std::vector<std::pair<std::string, std::string>> vars_;
	std::vector<std::pair<std::string, std::string>> globals_;
	unsigned rng_ = 1;
	int steps_ = 0;
};

}
