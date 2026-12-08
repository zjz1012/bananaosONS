#include "vnds.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace vnds {
namespace {

struct Image {
	int w = 0, h = 0;
	std::vector<uint8_t> rgba;
};

struct Panel {
	uint32_t crtc = 0, conn = 0, fb = 0, handle = 0;
	uint32_t w = 0, h = 0, stride = 0;
	uint64_t size = 0;
	uint8_t* map = nullptr;
	drmModeModeInfo mode {};
};

struct Touch {
	int fd = -1;
	int minX = 0, maxX = 1, minY = 0, maxY = 1;
	int x = 0, y = 0;
	bool down = false;
	bool wasDown = false;
};

struct ChoiceBox { int x, y, w, h, index; };

int drmFd = -1;
Panel top, bottom;
FT_Library ft {};
FT_Face face {};
pid_t musicPid = -1;
pid_t soundPid = -1;
std::vector<ChoiceBox> boxes;
bool backlog = false;
std::string status;
int statusFrames = 0;

void px(Panel& p, int x, int y, uint32_t rgb)
{
	if (x < 0 || y < 0 || x >= static_cast<int>(p.w) || y >= static_cast<int>(p.h)) return;
	auto* d = reinterpret_cast<uint32_t*>(p.map + static_cast<uint64_t>(y) * p.stride);
	d[x] = rgb;
}

void fill(Panel& p, uint32_t rgb)
{
	for (uint32_t y = 0; y < p.h; y++)
		for (uint32_t x = 0; x < p.w; x++) px(p, static_cast<int>(x), static_cast<int>(y), rgb);
}

void blit(Panel& dst, int dx, int dy, int dw, int dh, const Image& src)
{
	if (src.w <= 0 || src.h <= 0 || dw <= 0 || dh <= 0) return;
	for (int y = 0; y < dh; y++) {
		int sy = y * src.h / dh;
		for (int x = 0; x < dw; x++) {
			int sx = x * src.w / dw;
			auto* s = &src.rgba[(static_cast<size_t>(sy) * src.w + sx) * 4];
			if (s[3] < 16) continue;
			px(dst, dx + x, dy + y, (s[0] << 16) | (s[1] << 8) | s[2]);
		}
	}
}

bool loadPpm(const std::string& path, Image& img)
{
	std::ifstream in(path);
	std::string magic;
	in >> magic;
	if (magic != "P3" && magic != "P6") return false;
	int w = 0, h = 0, maxv = 0;
	in >> w >> h >> maxv;
	if (w <= 0 || h <= 0 || maxv <= 0) return false;
	img.w = w;
	img.h = h;
	img.rgba.assign(static_cast<size_t>(w) * h * 4, 255);
	if (magic == "P3") {
		for (int i = 0; i < w * h; i++) {
			int r = 0, g = 0, b = 0;
			in >> r >> g >> b;
			img.rgba[i * 4] = static_cast<uint8_t>(r);
			img.rgba[i * 4 + 1] = static_cast<uint8_t>(g);
			img.rgba[i * 4 + 2] = static_cast<uint8_t>(b);
		}
		return static_cast<bool>(in);
	}
	in.get();
	for (int i = 0; i < w * h; i++) {
		unsigned char rgb[3];
		in.read(reinterpret_cast<char*>(rgb), 3);
		img.rgba[i * 4] = rgb[0];
		img.rgba[i * 4 + 1] = rgb[1];
		img.rgba[i * 4 + 2] = rgb[2];
	}
	return static_cast<bool>(in);
}

bool loadBmp(const std::string& path, Image& img)
{
	std::ifstream in(path, std::ios::binary);
	unsigned char hdr[54];
	in.read(reinterpret_cast<char*>(hdr), 54);
	if (!in || hdr[0] != 'B' || hdr[1] != 'M') return false;
	int off = hdr[10] | (hdr[11] << 8) | (hdr[12] << 16) | (hdr[13] << 24);
	int w = hdr[18] | (hdr[19] << 8) | (hdr[20] << 16) | (hdr[21] << 24);
	int h = hdr[22] | (hdr[23] << 8) | (hdr[24] << 16) | (hdr[25] << 24);
	int bits = hdr[28] | (hdr[29] << 8);
	if (w <= 0 || h == 0 || (bits != 24 && bits != 32)) return false;
	bool flip = h > 0;
	if (h < 0) h = -h;
	img.w = w;
	img.h = h;
	img.rgba.assign(static_cast<size_t>(w) * h * 4, 255);
	in.seekg(off);
	int row = ((w * (bits / 8) + 3) / 4) * 4;
	std::vector<unsigned char> scan(static_cast<size_t>(row));
	for (int y = 0; y < h; y++) {
		in.read(reinterpret_cast<char*>(scan.data()), row);
		int dy = flip ? h - 1 - y : y;
		for (int x = 0; x < w; x++) {
			auto* d = &img.rgba[(static_cast<size_t>(dy) * w + x) * 4];
			d[2] = scan[x * (bits / 8)];
			d[1] = scan[x * (bits / 8) + 1];
			d[0] = scan[x * (bits / 8) + 2];
			d[3] = bits == 32 ? scan[x * 4 + 3] : 255;
		}
	}
	return true;
}

#ifdef HAVE_PNG
#include <png.h>
bool loadPng(const std::string& path, Image& img)
{
	FILE* fp = std::fopen(path.c_str(), "rb");
	if (!fp) return false;
	png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	png_infop info = png ? png_create_info_struct(png) : nullptr;
	if (!png || !info || setjmp(png_jmpbuf(png))) {
		png_destroy_read_struct(&png, &info, nullptr);
		std::fclose(fp);
		return false;
	}
	png_init_io(png, fp);
	png_read_info(png, info);
	png_set_strip_16(png);
	png_set_palette_to_rgb(png);
	png_set_expand(png);
	png_read_update_info(png, info);
	img.w = static_cast<int>(png_get_image_width(png, info));
	img.h = static_cast<int>(png_get_image_height(png, info));
	int ch = png_get_channels(png, info);
	std::vector<png_bytep> rows(static_cast<size_t>(img.h));
	std::vector<unsigned char> raw(static_cast<size_t>(img.w) * img.h * ch);
	for (int y = 0; y < img.h; y++) rows[y] = raw.data() + static_cast<size_t>(y) * img.w * ch;
	png_read_image(png, rows.data());
	png_destroy_read_struct(&png, &info, nullptr);
	std::fclose(fp);
	img.rgba.assign(static_cast<size_t>(img.w) * img.h * 4, 255);
	for (int i = 0; i < img.w * img.h; i++) {
		img.rgba[i * 4] = raw[i * ch];
		img.rgba[i * 4 + 1] = ch > 1 ? raw[i * ch + 1] : raw[i * ch];
		img.rgba[i * 4 + 2] = ch > 2 ? raw[i * ch + 2] : raw[i * ch];
		img.rgba[i * 4 + 3] = ch > 3 ? raw[i * ch + 3] : 255;
	}
	return true;
}
#endif

const Image* imageFor(const std::string& root, const std::string& rel)
{
	static std::vector<std::pair<std::string, Image>> cache;
	if (rel.empty()) return nullptr;
	for (auto& c : cache) if (c.first == rel) return &c.second;
	Image img;
	auto path = root + "/" + rel;
	bool ok = loadPpm(path, img) || loadBmp(path, img);
#ifdef HAVE_PNG
	if (!ok) ok = loadPng(path, img);
#endif
	if (!ok) return nullptr;
	cache.push_back({rel, std::move(img)});
	return &cache.back().second;
}

bool openPanel(const char* typeName, uint32_t typeId, Panel& panel)
{
	drmModeRes* res = drmModeGetResources(drmFd);
	if (!res) return false;
	bool found = false;
	for (int i = 0; i < res->count_connectors && !found; i++) {
		drmModeConnector* c = drmModeGetConnector(drmFd, res->connectors[i]);
		if (!c) continue;
		const char* tn = drmModeGetConnectorTypeName(c->connector_type);
		bool mine = c->connection == DRM_MODE_CONNECTED && tn && std::strcmp(tn, typeName) == 0 &&
			c->connector_type_id == typeId && c->count_modes > 0;
		if (mine) {
			panel.conn = c->connector_id;
			panel.mode = c->modes[0];
			for (int m = 0; m < c->count_modes; m++)
				if (c->modes[m].type & DRM_MODE_TYPE_PREFERRED) panel.mode = c->modes[m];
			if (c->encoder_id) {
				if (drmModeEncoder* e = drmModeGetEncoder(drmFd, c->encoder_id)) {
					panel.crtc = e->crtc_id;
					drmModeFreeEncoder(e);
				}
			}
			if (!panel.crtc) {
				for (int e = 0; e < res->count_encoders && !panel.crtc; e++) {
					drmModeEncoder* enc = drmModeGetEncoder(drmFd, res->encoders[e]);
					if (!enc) continue;
					for (int k = 0; k < res->count_crtcs; k++)
						if (enc->possible_crtcs & (1u << k)) panel.crtc = res->crtcs[k];
					drmModeFreeEncoder(enc);
				}
			}
			found = panel.crtc != 0;
		}
		drmModeFreeConnector(c);
	}
	drmModeFreeResources(res);
	if (!found) return false;
	drm_mode_create_dumb create {};
	create.width = panel.mode.hdisplay;
	create.height = panel.mode.vdisplay;
	create.bpp = 32;
	if (drmIoctl(drmFd, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) return false;
	panel.handle = create.handle;
	panel.w = create.width;
	panel.h = create.height;
	panel.stride = create.pitch;
	panel.size = create.size;
	drm_mode_map_dumb map {};
	map.handle = create.handle;
	if (drmIoctl(drmFd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) return false;
	panel.map = static_cast<uint8_t*>(mmap(nullptr, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, drmFd, static_cast<off_t>(map.offset)));
	if (panel.map == MAP_FAILED) { panel.map = nullptr; return false; }
	if (drmModeAddFB(drmFd, panel.w, panel.h, 24, 32, panel.stride, panel.handle, &panel.fb)) return false;
	if (drmModeSetCrtc(drmFd, panel.crtc, panel.fb, 0, 0, &panel.conn, 1, &panel.mode)) return false;
	return true;
}

std::string exeDir()
{
	char buf[512];
	ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
	if (n <= 0) return ".";
	buf[n] = 0;
	std::string path(buf);
	auto slash = path.find_last_of('/');
	return slash == std::string::npos ? "." : path.substr(0, slash);
}

bool openFont()
{
	auto beside = exeDir() + "/fonts/fusion-pixel-12px-proportional-zh_hans.ttf";
	const char* env = std::getenv("VNDS_FONT");
	const char* candidates[] = {
		env,
		beside.c_str(),
		"/usr/share/banana/rnds/fonts/fusion-pixel-12px-proportional-zh_hans.ttf",
		nullptr
	};
	if (FT_Init_FreeType(&ft)) return false;
	for (int i = 0; candidates[i]; i++) {
		if (!candidates[i] || !*candidates[i]) continue;
		if (!FT_New_Face(ft, candidates[i], 0, &face)) {
			FT_Select_Charmap(face, FT_ENCODING_UNICODE);
			int px = bottom.h >= 700 ? 36 : 28;
			FT_Set_Pixel_Sizes(face, 0, px);
			return true;
		}
	}
	return false;
}

int drawGlyph(Panel& p, int x, int y, uint32_t cp, uint32_t rgb)
{
	if (!face || FT_Load_Char(face, cp, FT_LOAD_RENDER)) return face ? (bottom.h >= 700 ? 36 : 28) : 16;
	auto* bmp = &face->glyph->bitmap;
	int ox = x + face->glyph->bitmap_left;
	int oy = y - face->glyph->bitmap_top;
	for (unsigned row = 0; row < bmp->rows; row++) {
		for (unsigned col = 0; col < bmp->width; col++) {
			unsigned char a = bmp->buffer[row * bmp->pitch + col];
			if (!a) continue;
			uint32_t r = ((rgb >> 16) & 255) * a / 255;
			uint32_t g = ((rgb >> 8) & 255) * a / 255;
			uint32_t b = (rgb & 255) * a / 255;
			px(p, ox + static_cast<int>(col), oy + static_cast<int>(row), (r << 16) | (g << 8) | b);
		}
	}
	return face->glyph->advance.x >> 6;
}

uint32_t utf8(const std::string& s, size_t& i)
{
	auto c = static_cast<unsigned char>(s[i++]);
	if (c < 0x80) return c;
	int need = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
	uint32_t cp = c & (need == 1 ? 0x1F : need == 2 ? 0x0F : 0x07);
	while (need-- && i < s.size()) cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
	return cp;
}

int drawText(Panel& p, int x, int y, const std::string& text, uint32_t rgb, int maxW)
{
	int cx = x;
	for (size_t i = 0; i < text.size();) {
		uint32_t cp = utf8(text, i);
		int adv = drawGlyph(p, cx, y, cp, rgb);
		if (maxW > 0 && cx + adv > x + maxW) break;
		cx += adv;
	}
	return cx;
}

int glyphAdvance(uint32_t cp)
{
	if (!face || FT_Load_Char(face, cp, FT_LOAD_DEFAULT)) return 16;
	return face->glyph->advance.x >> 6;
}

void drawWrapped(Panel& p, int x, int& y, const std::string& text, uint32_t rgb, int maxW, int lineH)
{
	std::string cur;
	int width = 0;
	auto flush = [&]() {
		if (cur.empty()) return;
		drawText(p, x, y, cur, rgb, 0);
		y += lineH;
		cur.clear();
		width = 0;
	};
	for (size_t i = 0; i < text.size();) {
		size_t at = i;
		uint32_t cp = utf8(text, i);
		int adv = glyphAdvance(cp);
		if (maxW > 0 && width + adv > maxW) flush();
		cur.append(text, at, i - at);
		width += adv;
	}
	flush();
}

void paintScene(const Novel& novel)
{
	fill(top, 0x000000);
	const auto& v = novel.view();
	Image canvas;
	canvas.w = v.sceneW;
	canvas.h = v.sceneH;
	canvas.rgba.assign(static_cast<size_t>(canvas.w) * canvas.h * 4, 0);
	auto stamp = [&](const Image* img, int dx, int dy, int dw, int dh) {
		if (!img) return;
		for (int y = 0; y < dh; y++) {
			int sy = img->h ? y * img->h / dh : 0;
			for (int x = 0; x < dw; x++) {
				if (dx + x < 0 || dy + y < 0 || dx + x >= canvas.w || dy + y >= canvas.h) continue;
				int sx = img->w ? x * img->w / dw : 0;
				auto* s = &img->rgba[(static_cast<size_t>(sy) * img->w + sx) * 4];
				auto* d = &canvas.rgba[(static_cast<size_t>(dy + y) * canvas.w + dx + x) * 4];
				d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
			}
		}
	};
	if (const Image* bg = imageFor(novel.root(), v.background)) stamp(bg, 0, 0, canvas.w, canvas.h);
	for (auto& s : v.sprites)
		if (const Image* sp = imageFor(novel.root(), s.file)) stamp(sp, s.x, s.y, sp->w, sp->h);
	int dw = static_cast<int>(top.w), dh = static_cast<int>(top.h);
	int scaleW = dw, scaleH = canvas.h * dw / canvas.w;
	if (scaleH > dh) { scaleH = dh; scaleW = canvas.w * dh / canvas.h; }
	int ox = (dw - scaleW) / 2, oy = (dh - scaleH) / 2;
	Image wrapped { canvas.w, canvas.h, canvas.rgba };
	blit(top, ox, oy, scaleW, scaleH, wrapped);
}

void paintBottom(const Novel& novel)
{
	fill(bottom, 0x141824);
	boxes.clear();
	const auto& v = novel.view();
	int margin = bottom.w >= 900 ? 48 : 28;
	int lineH = bottom.h >= 700 ? 52 : 40;
	int y = lineH + 8;
	if (!status.empty()) drawText(bottom, margin, y, status, 0xE8C56B, static_cast<int>(bottom.w) - margin * 2);
	y += lineH;
	if (backlog) {
		drawText(bottom, margin, y, "回顾", 0x9AA4C4, 0);
		y += lineH;
		int start = static_cast<int>(v.backlog.size()) > 8 ? static_cast<int>(v.backlog.size()) - 8 : 0;
		for (int i = start; i < static_cast<int>(v.backlog.size()); i++) {
			drawText(bottom, margin, y, v.backlog[i], 0xE8E6E3, static_cast<int>(bottom.w) - margin * 2);
			y += lineH;
		}
	} else {
		int textW = static_cast<int>(bottom.w) - margin * 2;
		if (!v.speaker.empty()) drawWrapped(bottom, margin, y, v.speaker, 0xF0C14D, textW, lineH);
		for (auto& line : v.lines) drawWrapped(bottom, margin, y, line, 0xF4F1EA, textW, lineH);
		y += lineH / 2;
		for (int i = 0; i < static_cast<int>(v.choices.size()); i++) {
			bool on = i == v.choiceIndex;
			drawWrapped(bottom, margin, y, (on ? "> " : "  ") + v.choices[i], on ? 0xF0C14D : 0xD5D8E6, static_cast<int>(bottom.w) - margin * 2, lineH);
			y -= lineH;
			boxes.push_back({margin, y - lineH + 8, static_cast<int>(bottom.w) - margin * 2, lineH, i});
			y += lineH;
		}
		if (v.finished) drawWrapped(bottom, margin, y, "结束。按 A 返回列表。", 0x9AA4C4, textW, lineH);
	}
	drawText(bottom, margin, static_cast<int>(bottom.h) - 24, "A 继续    B 回顾    START 存档    SELECT 读档    MENU 退出", 0x8E95B0, static_cast<int>(bottom.w) - margin * 2);
}

void stopPid(pid_t& pid)
{
	if (pid <= 0) return;
	kill(pid, SIGTERM);
	waitpid(pid, nullptr, 0);
	pid = -1;
}

void playFile(pid_t& slot, const std::string& path)
{
	stopPid(slot);
	if (path.empty()) return;
	pid_t pid = fork();
	if (pid < 0) return;
	if (pid == 0) {
		execlp("aplay", "aplay", "-q", path.c_str(), static_cast<char*>(nullptr));
		_exit(1);
	}
	slot = pid;
}

int absAxis(int fd, int code, int fallbackMin, int* maxOut)
{
	struct input_absinfo info {};
	if (ioctl(fd, EVIOCGABS(code), &info) < 0 || info.maximum <= info.minimum) {
		*maxOut = fallbackMin + 1;
		return fallbackMin;
	}
	*maxOut = info.maximum;
	return info.minimum;
}

void openTouch(Touch& t)
{
	for (int i = 0; i < 32 && t.fd < 0; i++) {
		char path[64];
		std::snprintf(path, sizeof path, "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK);
		if (fd < 0) continue;
		char link[256], real[512];
		std::snprintf(link, sizeof link, "/sys/class/input/event%d/device", i);
		bool bottomTouch = false;
		if (realpath(link, real)) bottomTouch = std::strstr(real, "fe5e0000") != nullptr;
		char name[128] = {};
		ioctl(fd, EVIOCGNAME(sizeof name), name);
		if (!bottomTouch && std::strstr(name, "goodix")) bottomTouch = true;
		if (!bottomTouch) { close(fd); continue; }
		t.fd = fd;
		t.minX = absAxis(fd, ABS_MT_POSITION_X, 0, &t.maxX);
		if (t.maxX <= t.minX) t.minX = absAxis(fd, ABS_X, 0, &t.maxX);
		t.minY = absAxis(fd, ABS_MT_POSITION_Y, 0, &t.maxY);
		if (t.maxY <= t.minY) t.minY = absAxis(fd, ABS_Y, 0, &t.maxY);
	}
}

std::vector<int> openKeys()
{
	std::vector<int> fds;
	for (int i = 0; i < 32; i++) {
		char path[64];
		std::snprintf(path, sizeof path, "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK);
		if (fd < 0) continue;
		unsigned long bits[8] = {};
		if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0) { close(fd); continue; }
		auto has = [&](int code) { return (bits[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1; };
		if (has(BTN_EAST) || has(KEY_ENTER) || has(BTN_SOUTH)) fds.push_back(fd);
		else close(fd);
	}
	return fds;
}

void saveSlot(Novel& novel)
{
	std::string dir = novel.root() + "/save";
	mkdir(dir.c_str(), 0755);
	status = novel.save(dir + "/slot1.vnds") ? "已存档" : "存档失败";
	statusFrames = 90;
}

void loadSlot(Novel& novel)
{
	status = novel.load(novel.root() + "/save/slot1.vnds") ? "已读档" : "没有存档";
	statusFrames = 90;
	backlog = false;
}

enum class Act { None, Advance, Back, Save, Load, Up, Down, Quit };
Act act = Act::None;
int tapX = 0, tapY = 0;
bool tapped = false;

void onKey(int code, int value)
{
	if (value != 1) return;
	if (code == BTN_MODE || code == KEY_F1 || code == KEY_HOME) act = Act::Quit;
	else if (code == BTN_SOUTH || code == KEY_BACKSPACE || code == KEY_ESC) act = Act::Back;
	else if (code == BTN_START || code == KEY_S) act = Act::Save;
	else if (code == BTN_SELECT || code == KEY_TAB) act = Act::Load;
	else if (code == KEY_UP || code == BTN_DPAD_UP) act = Act::Up;
	else if (code == KEY_DOWN || code == BTN_DPAD_DOWN) act = Act::Down;
	else if (code == BTN_EAST || code == KEY_ENTER) act = Act::Advance;
}

void readTouch(Touch& t)
{
	if (t.fd < 0) return;
	input_event ev {};
	while (read(t.fd, &ev, sizeof ev) == sizeof ev) {
		if (ev.type == EV_ABS && (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X)) t.x = ev.value;
		else if (ev.type == EV_ABS && (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y)) t.y = ev.value;
		else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) t.down = ev.value != 0;
		else if (ev.type == EV_ABS && ev.code == ABS_MT_TRACKING_ID) t.down = ev.value >= 0;
		else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
			if (!t.down && t.wasDown) {
				tapX = (t.x - t.minX) * static_cast<int>(bottom.w) / (t.maxX - t.minX);
				tapY = (t.y - t.minY) * static_cast<int>(bottom.h) / (t.maxY - t.minY);
				tapped = true;
			}
			t.wasDown = t.down;
		}
	}
}

struct Item { std::string name, root; };

bool isNovel(const std::string& root)
{
	std::ifstream in(root + "/script/main.scr");
	return static_cast<bool>(in);
}

std::string baseName(const std::string& path)
{
	auto slash = path.find_last_of('/');
	auto name = slash == std::string::npos ? path : path.substr(slash + 1);
	return name.empty() ? path : name;
}

void addUnique(std::vector<Item>& items, const std::string& root, const std::string& name)
{
	if (!isNovel(root)) return;
	for (auto& it : items) if (it.root == root) return;
	items.push_back({name, root});
}

std::vector<Item> collect(const std::string& start)
{
	std::vector<Item> items;
	if (!start.empty()) addUnique(items, start, baseName(start));
	addUnique(items, "/data/roms/ons", "ons");
	if (DIR* d = opendir("/data/roms/ons")) {
		while (dirent* e = readdir(d)) {
			if (e->d_name[0] == '.') continue;
			addUnique(items, std::string("/data/roms/ons/") + e->d_name, e->d_name);
		}
		closedir(d);
	}
	addUnique(items, exeDir() + "/sample", "试玩");
	return items;
}

void paintShelf(const std::vector<Item>& items, int index)
{
	fill(top, 0x1a140c);
	int margin = top.w >= 900 ? 48 : 28;
	int lineH = top.h >= 700 ? 56 : 42;
	drawText(top, margin, lineH + 8, "bananaosONS", 0xF0C14D, static_cast<int>(top.w) - margin * 2);
	if (!items.empty()) drawText(top, margin, lineH * 3, items[index].name, 0xF4F1EA, static_cast<int>(top.w) - margin * 2);
	fill(bottom, 0x141824);
	boxes.clear();
	int marginB = bottom.w >= 900 ? 48 : 28;
	int lineB = bottom.h >= 700 ? 52 : 40;
	int y = lineB + 8;
	if (items.empty())
		drawText(bottom, marginB, y, "没有小说。请放到 /data/roms/ons/作品名/", 0xF4F1EA, static_cast<int>(bottom.w) - marginB * 2);
	for (int i = 0; i < static_cast<int>(items.size()); i++) {
		bool on = i == index;
		drawText(bottom, marginB, y, (on ? "> " : "  ") + items[i].name, on ? 0xF0C14D : 0xD5D8E6, static_cast<int>(bottom.w) - marginB * 2);
		boxes.push_back({marginB, y - lineB + 8, static_cast<int>(bottom.w) - marginB * 2, lineB, i});
		y += lineB;
	}
	drawText(bottom, marginB, static_cast<int>(bottom.h) - 24, "A 开始    上下 选择    B 或 MENU 退出", 0x8E95B0, static_cast<int>(bottom.w) - marginB * 2);
}

void pollInput(Touch& touch, const std::vector<int>& keys)
{
	pollfd pfds[40];
	int n = 0;
	if (touch.fd >= 0) pfds[n++] = {touch.fd, POLLIN, 0};
	for (int fd : keys) pfds[n++] = {fd, POLLIN, 0};
	poll(pfds, static_cast<nfds_t>(n), 200);
	readTouch(touch);
	for (int fd : keys) {
		input_event ev {};
		while (read(fd, &ev, sizeof ev) == static_cast<ssize_t>(sizeof ev))
			if (ev.type == EV_KEY) onKey(ev.code, ev.value);
	}
}

} // namespace

int runDevice(const std::string& start)
{
	drmFd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
	if (drmFd < 0) {
		std::perror("bananaosONS: /dev/dri/card0");
		return 1;
	}
	if (!openPanel("DSI", 2, top) || !openPanel("DSI", 1, bottom)) {
		if (!openPanel("Virtual", 2, top) || !openPanel("Virtual", 1, bottom)) {
			std::fprintf(stderr, "bananaosONS: two panels were not available\n");
			return 1;
		}
	}
	openFont();
	Touch touch;
	openTouch(touch);
	auto keys = openKeys();
	auto items = collect(start);
	int index = 0;
	bool direct = !start.empty() && isNovel(start);
	Novel* novel = nullptr;
	bool playing = false;
	std::string lastMusic, lastSound;
	auto leave = [&]() {
		stopPid(musicPid);
		stopPid(soundPid);
		lastMusic.clear();
		lastSound.clear();
		delete novel;
		novel = nullptr;
		playing = false;
		backlog = false;
	};
	if (direct) {
		novel = new Novel(start);
		playing = novel->start();
		if (!playing) leave();
	}
	while (true) {
		act = Act::None;
		tapped = false;
		if (!playing) {
			if (index >= static_cast<int>(items.size())) index = 0;
			paintShelf(items, index);
			pollInput(touch, keys);
			if (act == Act::Quit || act == Act::Back) break;
			if (act == Act::Up && index > 0) index--;
			if (act == Act::Down && index + 1 < static_cast<int>(items.size())) index++;
			if (tapped) {
				for (auto& b : boxes)
					if (tapX >= b.x && tapY >= b.y && tapX < b.x + b.w && tapY < b.y + b.h) index = b.index;
				act = Act::Advance;
			}
			if (act == Act::Advance && !items.empty()) {
				novel = new Novel(items[index].root);
				playing = novel->start();
				if (!playing) leave();
			}
			continue;
		}
		if (statusFrames > 0 && --statusFrames == 0) status.clear();
		if (novel->view().waitingDelay) {
			poll(nullptr, 0, novel->view().delayFrames * 1000 / 60);
			novel->finishDelay();
		}
		auto music = novel->view().music.empty() ? std::string() : novel->root() + "/" + novel->view().music;
		if (music != lastMusic) { lastMusic = music; playFile(musicPid, music); }
		auto sound = novel->view().sound.empty() ? std::string() : novel->root() + "/" + novel->view().sound;
		if (sound != lastSound) { lastSound = sound; playFile(soundPid, sound); }
		paintScene(*novel);
		paintBottom(*novel);
		pollInput(touch, keys);
		if (act == Act::Quit) break;
		if (backlog && (act == Act::Advance || act == Act::Back || tapped)) { backlog = false; continue; }
		if (act == Act::Back) { backlog = !backlog; continue; }
		if (novel->view().finished && (act == Act::Advance || tapped)) {
			bool one = direct;
			leave();
			if (one) break;
			continue;
		}
		if (novel->view().waitingChoice) {
			if (act == Act::Up) novel->moveChoice(-1);
			else if (act == Act::Down) novel->moveChoice(1);
			else if (tapped) {
				for (auto& b : boxes)
					if (tapX >= b.x && tapY >= b.y && tapX < b.x + b.w && tapY < b.y + b.h) novel->choose(b.index);
			} else if (act == Act::Advance) novel->choose(novel->view().choiceIndex);
		} else if (act == Act::Advance || tapped) novel->advance();
		if (act == Act::Save) saveSlot(*novel);
		if (act == Act::Load) loadSlot(*novel);
	}
	leave();
	return 0;
}

} // namespace vnds
