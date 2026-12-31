# TapePreserve para Linux Mint
#
# Requisitos:
#   sudo apt install build-essential pkg-config libgtk-3-dev libraw1394-dev libavc1394-dev dvgrab ffmpeg
#
# Objetivos:
#   make probar      # pruebas del núcleo de división (sin cámara)
#   make sonda       # -> build/sonda       (diagnóstico y captura de prueba)
#   make app         # -> build/tapepreserve (aplicación GTK 3)
#   make instalador  # -> build/tapepreserve_<versión>_<arch>.deb
#   make limpiar

CXX        := g++
STD        ?= -std=c++14
OPT        ?= -O2

WARN       := -Wall \
              -Wno-unused-variable \
              -Wno-unused-function \
              -Wno-format-security

VERSION    := $(shell cat VERSION 2>/dev/null || echo 0.4.0)
BUILD      := build
OBJ_DIR    := $(BUILD)/obj

PKGS       := gtk+-3.0 libraw1394 libavc1394
PKG_CFLAGS := $(shell pkg-config --cflags $(PKGS) 2>/dev/null)
PKG_LIBS   := $(shell pkg-config --libs $(PKGS) 2>/dev/null)

INCLUDES   := -Isrc
CXXFLAGS   := $(STD) $(OPT) $(WARN) $(INCLUDES) $(PKG_CFLAGS) -pthread
LDFLAGS    := $(PKG_LIBS) -pthread

DIV_SRCS   := src/dvmeta.cpp \
              src/nucleo/sha256.cpp \
              src/nucleo/comun.cpp \
              src/nucleo/informe.cpp \
              src/nucleo/divisor.cpp \
              src/nucleo/dvgrab_util.cpp \
              src/nucleo/analizador.cpp
CORE_SRCS  := $(DIV_SRCS) \
              src/nucleo/vista_previa.cpp \
              src/nucleo/motor_linux.cpp

APP_SRCS   := src/linux/main_gtk.cpp
APP_OBJS   := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(CORE_SRCS) $(APP_SRCS))
APP_BIN    := $(BUILD)/tapepreserve

SONDA_SRCS := src/linux/sonda_linux.cpp $(CORE_SRCS)
SONDA_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SONDA_SRCS))
SONDA_BIN  := $(BUILD)/sonda

TEST_SRCS  := tests/prueba_nucleo.cpp $(DIV_SRCS)
TEST_OBJS  := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(TEST_SRCS))
TEST_BIN   := $(BUILD)/prueba_nucleo

.PHONY: all sonda app limpiar clean probar instalador deb

all: sonda app

sonda: $(SONDA_BIN)

$(SONDA_BIN): $(SONDA_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -o $@ $(SONDA_OBJS) $(LDFLAGS)
	@echo "Compilado: $@"

app: $(APP_BIN)

$(APP_BIN): $(APP_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -o $@ $(APP_OBJS) $(LDFLAGS)
	@echo "Compilado: $@"

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

probar: $(TEST_BIN)
	./$(TEST_BIN) $(BUILD)/pruebas

$(TEST_BIN): $(TEST_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -o $@ $(TEST_OBJS)
	@echo "Compilado: $@"

instalador: app
	bash herramientas/crear_deb.sh

deb: instalador

limpiar:
	rm -rf $(BUILD)

clean: limpiar
