ARG UBUNTU_VERSION=25.10

# KWin effects must match the compositor ABI. KDE neon User uses Ubuntu Noble.
FROM ubuntu:24.04 AS kwin
ARG KWIN_VERSION=6.8.4
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl && \
	curl -fsSL https://archive.neon.kde.org/public.key -o /tmp/neon.key && \
	echo "ee86878b3be00f5c99da50974ee7c5141a163d0e00fccb889398f1a33e112584  /tmp/neon.key" | sha256sum -c - && \
	mv /tmp/neon.key /etc/apt/keyrings/neon.asc && \
	echo "deb [signed-by=/etc/apt/keyrings/neon.asc] https://archive.neon.kde.org/user noble main" > /etc/apt/sources.list.d/neon.list && \
	apt-get update && apt-get install -y --no-install-recommends \
		build-essential cmake ninja-build git \
		kwin-dev="4:${KWIN_VERSION}-*" kwin-wayland="4:${KWIN_VERSION}-*" \
		kwin-common="4:${KWIN_VERSION}-*" kwin-data="4:${KWIN_VERSION}-*" \
		dbus-daemon dbus-bin xwayland kdialog libgl1-mesa-dri && \
	rm -rf /var/lib/apt/lists/*
RUN install -d -m 1777 /tmp/.X11-unix
RUN curl -fsSL --retry 3 https://ziglang.org/download/0.14.0/zig-linux-x86_64-0.14.0.tar.xz -o /tmp/zig.tar.xz && \
	echo "473ec26806133cf4d1918caf1a410f8403a13d979726a9045b421b685031a982  /tmp/zig.tar.xz" | sha256sum -c - && \
	mkdir /opt/zig && tar -xJf /tmp/zig.tar.xz -C /opt/zig --strip-components=1 && \
	ln -s /opt/zig/zig /usr/local/bin/zig && rm /tmp/zig.tar.xz
USER ubuntu

FROM ubuntu:${UBUNTU_VERSION} AS x11

ARG USERNAME=vscode
ARG USER_UID=1000
ARG USER_GID=$USER_UID

RUN userdel --force --remove ubuntu 2>/dev/null || true && \
	groupadd --gid $USER_GID $USERNAME && \
	useradd --create-home --shell /bin/bash --uid $USER_UID --gid $USER_GID $USERNAME

RUN apt-get update && apt-get install -y \
	bash-completion \
	bat \
	curl \
	direnv \
	file \
	git \
	jq \
	shellcheck \
	shfmt \
	ripgrep

RUN curl -fsSL https://github.com/tamasfe/taplo/releases/latest/download/taplo-linux-x86_64.gz \
	| gzip -d - | install -m 755 /dev/stdin /usr/local/bin/taplo

RUN (type -p wget >/dev/null || (apt update && apt install wget -y)) \
	&& mkdir -p -m 755 /etc/apt/keyrings \
	&& out=$(mktemp) && wget -nv -O$out https://cli.github.com/packages/githubcli-archive-keyring.gpg \
	&& cat $out | tee /etc/apt/keyrings/githubcli-archive-keyring.gpg > /dev/null \
	&& chmod go+r /etc/apt/keyrings/githubcli-archive-keyring.gpg \
	&& mkdir -p -m 755 /etc/apt/sources.list.d \
	&& echo "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/githubcli-archive-keyring.gpg] https://cli.github.com/packages stable main" | tee /etc/apt/sources.list.d/github-cli.list > /dev/null \
	&& apt update \
	&& apt install gh -y \
	&& rm -fr $out

RUN curl -fsSL https://deb.nodesource.com/setup_24.x | bash - && \
	apt update && \
	apt install -y nodejs

RUN npm install -g \
	opencode-ai \
	@google/gemini-cli

RUN apt install zig -y
RUN mkdir -p /home/$USERNAME/.config /home/$USERNAME/.local/share && \
	chown -R $USERNAME:$USERNAME /home/$USERNAME/.config /home/$USERNAME/.local

USER $USERNAME
RUN curl -fsSL https://claude.ai/install.sh | bash
USER root

RUN apt install -y --no-install-recommends \
	libasound2-dev \
	libgl1-mesa-dev \
	libglu1-mesa-dev \
	libwayland-dev \
	libx11-dev \
	libxcb-composite0-dev \
	libxcb-damage0-dev \
	libxcb-image0-dev \
	libxcb-util0-dev \
	libxcb1-dev \
	libxcursor-dev \
	libxi-dev \
	libxinerama-dev \
	libxkbcommon-dev \
	libx11-xcb-dev \
	libglfw3-dev \
	libxrandr-dev \
	libxcb-keysyms1-dev
