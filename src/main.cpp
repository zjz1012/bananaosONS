#include "vnds.hpp"

#include <cstdlib>
#include <cstdio>
#include <iostream>
#include <string>

#ifdef WITH_DEVICE
namespace vnds {
int runDevice(const std::string& start);
}
#endif

namespace {

void printView(const vnds::View& v)
{
	std::cout << "---- 上屏 ----\n";
	std::cout << (v.background.empty() ? "(无背景)" : v.background) << "\n";
	for (auto& s : v.sprites) std::cout << "立绘 " << s.file << " @ " << s.x << "," << s.y << "\n";
	std::cout << "---- 下屏 ----\n";
	if (!v.speaker.empty()) std::cout << v.speaker << "\n";
	for (auto& line : v.lines) std::cout << line << "\n";
	for (int i = 0; i < static_cast<int>(v.choices.size()); i++)
		std::cout << (i == v.choiceIndex ? "> " : "  ") << (i + 1) << ". " << v.choices[i] << "\n";
	if (v.waitingDelay) std::cout << "(等待 " << v.delayFrames << " 帧)\n";
	if (v.finished) std::cout << "(结束)\n";
	if (!v.music.empty()) std::cout << "音乐 " << v.music << "\n";
}

int runText(vnds::Novel& novel)
{
	printView(novel.view());
	std::string line;
	while (!novel.view().finished && std::getline(std::cin, line)) {
		if (line == "q") return 0;
		if (line == "s") {
			auto path = novel.root() + "/save/slot1.vnds";
			std::string cmd = "mkdir -p \"" + novel.root() + "/save\"";
			if (std::system(cmd.c_str()) != 0) {}
			std::cout << (novel.save(path) ? "已存档\n" : "存档失败\n");
			continue;
		}
		if (line == "l") {
			auto path = novel.root() + "/save/slot1.vnds";
			std::cout << (novel.load(path) ? "已读档\n" : "读档失败\n");
			printView(novel.view());
			continue;
		}
		if (novel.view().waitingChoice) {
			if (line == "u") novel.moveChoice(-1);
			else if (line == "d") novel.moveChoice(1);
			else if (line.empty()) novel.choose(novel.view().choiceIndex);
			else novel.choose(std::atoi(line.c_str()) - 1);
		} else if (novel.view().waitingDelay) {
			novel.finishDelay();
		} else {
			novel.advance();
		}
		printView(novel.view());
	}
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	std::string root = argc > 1 ? argv[1] : "";
#ifdef WITH_DEVICE
	if (!std::getenv("VNDS_TEXT")) return vnds::runDevice(root);
#endif
	if (root.empty()) root = argc > 1 ? argv[1] : "sample";
	vnds::Novel novel(root);
	if (!novel.start()) {
		std::fprintf(stderr, "bananaosONS: no script/main.scr in %s\n", root.c_str());
		return 1;
	}
	return runText(novel);
}
