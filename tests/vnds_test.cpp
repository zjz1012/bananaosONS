#include "vnds.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>

namespace {

int fails = 0;

void expect(bool ok, const std::string& what)
{
	if (ok) { std::cout << "ok  " << what << "\n"; return; }
	std::cout << "FAIL " << what << "\n";
	fails++;
}

void writeFile(const std::string& path, const std::string& body)
{
	std::ofstream out(path);
	out << body;
}

std::string makeNovel()
{
	std::string root = "/tmp/vnds-ds-test";
	mkdir(root.c_str(), 0755);
	mkdir((root + "/script").c_str(), 0755);
	writeFile(root + "/img.ini", "width=320\nheight=240\n");
	writeFile(root + "/script/main.scr",
		"bgload room.ppm 0\n"
		"setimg face.ppm 10 20\n"
		"text @[ 向导 ]\n"
		"text 第一句\n"
		"text 第二句 $name\n"
		"choice 去窗边|留下\n"
		"if selected == 1\n"
		"setvar picked = selected\n"
		"jump end.scr window\n"
		"fi\n"
		"if selected == 2\n"
		"text 留在原地\n"
		"fi\n"
		"if selected == 9\n"
		"text 不该出现\n"
		"if selected == 9\n"
		"text 内层也不该出现\n"
		"fi\n"
		"fi\n"
		"text 共同的下一句\n"
		"delay 30\n"
		"music bgm.ogg\n"
		"endscript\n");
	writeFile(root + "/script/end.scr",
		"label window\n"
		"text 窗边\n");
	return root;
}

} // namespace

int main()
{
	auto root = makeNovel();
	vnds::Novel novel(root);
	novel.seed(1);
	expect(novel.view().sceneW == 320 && novel.view().sceneH == 240, "img.ini size");
	expect(novel.start(), "start");
	expect(novel.view().background == "background/room.ppm", "background");
	expect(novel.view().sprites.size() == 1 && novel.view().sprites[0].x == 10, "sprite");
	expect(novel.view().speaker == "向导", "speaker does not wait");
	expect(novel.view().waitingTap && novel.view().lines.size() == 1 && novel.view().lines[0] == "第一句", "first line waits");

	novel.advance();
	expect(novel.view().lines.size() == 2 && novel.view().lines[1] == "第二句 0", "unset $name is 0");
	expect(novel.view().waitingTap, "second line waits");

	novel.advance();
	expect(novel.view().waitingChoice && novel.view().choices.size() == 2, "choice waits");
	novel.choose(0);
	expect(novel.var("picked") == "1", "selected is 1-based and copied by bareword");
	expect(novel.scriptFile() == "end.scr", "jump to another script");
	expect(novel.view().waitingTap && novel.view().lines.back() == "窗边", "label in the other file");

	vnds::Novel stay(root);
	stay.start();
	stay.advance();
	stay.advance();
	stay.choose(1);
	expect(stay.view().lines.back() == "留在原地", "the other branch");
	stay.advance();
	expect(stay.view().lines.back() == "共同的下一句" && stay.view().waitingTap, "nested false if is skipped");
	stay.advance();
	expect(stay.view().waitingDelay && stay.view().delayFrames == 30, "delay waits in frames");
	stay.finishDelay();
	expect(stay.view().music == "sound/bgm.ogg" && stay.view().finished, "music then end");

	auto save = root + "/slot.vnds";
	vnds::Novel again(root);
	again.start();
	expect(again.save(save), "save");
	vnds::Novel loaded(root);
	expect(loaded.load(save), "load");
	expect(loaded.view().speaker == "向导" && loaded.view().waitingTap, "loaded page still waits");
	expect(loaded.view().background == "background/room.ppm", "loaded picture");

	std::cout << (fails ? std::to_string(fails) + " failed\n" : "all passed\n");
	return fails ? 1 : 0;
}
