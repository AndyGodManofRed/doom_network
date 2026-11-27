## install dependency
```
sudo apt update
sudo apt install -y \
    x11-utils \
    xserver-xephyr \
    x11-apps \
    libnsl-dev:amd64
```

## compile
```
cd linuxdoom-1.10/
make
```

## run doom

change below path to absolute path
```
export DOOMWADDIR=/......./DOOM/linuxdoom-1.10/linux
```

open xephyr disply window
```
DISPLAY=:0 Xephyr :3 \
    -screen 1280x800x8 \
    -ac \
    -nolisten tcp
```

open a new terminl and execute doom
```
DISPLAY=:3 ./linux/linuxxdoom -3
```
