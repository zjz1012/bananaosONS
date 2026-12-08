# bananaosONS

给 BananaOS 用的独立应用，不是系统的一部分，也不放在 BananaLinux 仓库里。上屏只画背景和立绘，下屏画名字、台词和选项。脚本格式是 VNDS，不是 ONScripter 的 `nscript.dat`。

## 操作

- 下屏点击，或 A：继续；选项里是确认当前项
- 上下：移动选项
- B：打开或关闭回顾
- START：存到小说目录的 `save/slot1.vnds`
- SELECT：读取这个存档

## 小说目录

```
小说/
  img.ini          width= 与 height=
  script/main.scr
  background/      bgload 用的图
  foreground/      setimg 用的图
  sound/           music 和 sound 用的音频
  save/            阅读器自己写入
```

第一版能执行：`text`、`bgload`、`setimg`、`sound`、`music`、`setvar`、`gsetvar`、`random`、`delay`、`choice`、`if` / `fi`、`label`、`goto`、`jump`、`cleartext`、`endscript`。图片支持 PPM、BMP，设备编译带 libpng 时也支持 PNG。音频用系统里的 `aplay`，所以先准备 WAV。

把整本小说放到掌机的 `/data/roms/ons/`，或启动时把目录路径传给程序。

## 编译

逻辑测试在电脑上：

```sh
make test
make host
./vnds-host sample
```

`vnds-host` 是文字界面。空行继续，`1` / `2` 选选项，`s` 存档，`l` 读档，`q` 退出。

掌机上的双屏程序需要 libdrm、FreeType、libpng：

```sh
make device
./launch.sh /data/roms/ons
```

中文使用系统里的融合像素字体：`/usr/share/banana/rnds/fonts/fusion-pixel-12px-proportional-zh_hans.ttf`。换字体时设置 `VNDS_FONT`。

## 放进 Ports

在设备上 `make device` 之后，把本目录和 `port/bananaosONS.sh` 按下面这样拷到数据分区：

```
/data/roms/ports/bananaosONS.sh
/data/roms/ports/bananaosONS/    本目录，含编好的 bananaosONS
```

这是测试包，没有打进固件，也没有商店条目。
