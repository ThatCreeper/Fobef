#include <iostream>
#include "libretro.h"
#include "Windows.h"
#include <GL/glew.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#pragma comment(lib, "winmm.lib")

static unsigned g_joy[RETRO_DEVICE_ID_JOYPAD_R3 + 1] = { 0 };
static float g_scale = 3;

struct {
	HMODULE module;
	void (*retro_init)(void);
	void (*retro_deinit)(void);
	unsigned (*retro_api_version)(void);
	void (*retro_get_system_info)(struct retro_system_info *info);
	void (*retro_get_system_av_info)(struct retro_system_av_info *info);
	void (*retro_set_controller_port_device)(unsigned port, unsigned device);
	void (*retro_reset)(void);
	void (*retro_run)(void);
	size_t(*retro_serialize_size)(void);
	bool (*retro_serialize)(void *data, size_t size);
	bool (*retro_unserialize)(const void *data, size_t size);
	//	void retro_cheat_reset(void);
	//	void retro_cheat_set(unsigned index, bool enabled, const char *code);
	bool (*retro_load_game)(const struct retro_game_info *game);
	//	bool retro_load_game_special(unsigned game_type, const struct retro_game_info *info, size_t num_info);
	void (*retro_unload_game)(void);
	//	unsigned retro_get_region(void);
	//	void *retro_get_memory_data(unsigned id);
	//	size_t retro_get_memory_size(unsigned id);
} g_retro;

struct keymap {
	unsigned k;
	unsigned rk;
};

struct keymap g_binds[] = {
	{ SDL_SCANCODE_X, RETRO_DEVICE_ID_JOYPAD_A },
	{ SDL_SCANCODE_Z, RETRO_DEVICE_ID_JOYPAD_B },
	{ SDL_SCANCODE_A, RETRO_DEVICE_ID_JOYPAD_Y },
	{ SDL_SCANCODE_S, RETRO_DEVICE_ID_JOYPAD_X },
	{ SDL_SCANCODE_Q, RETRO_DEVICE_ID_JOYPAD_L },
	{ SDL_SCANCODE_W, RETRO_DEVICE_ID_JOYPAD_R },
	{ SDL_SCANCODE_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ SDL_SCANCODE_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ SDL_SCANCODE_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ SDL_SCANCODE_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ SDL_SCANCODE_RETURN, RETRO_DEVICE_ID_JOYPAD_START },
	{ SDL_SCANCODE_BACKSPACE, RETRO_DEVICE_ID_JOYPAD_SELECT },

	{ 0, 0 }
};

static GLfloat g_vertex[] = {
	-1.0f, -1.0f, // left-bottom
	-1.0f,  1.0f, // left-top
	 1.0f, -1.0f, // right-bottom
	 1.0f,  1.0f, // right-top
};
static GLfloat g_texcoords[] = {
	0.0f,  1.0f,
	0.0f,  0.0f,
	1.0f,  1.0f,
	1.0f,  0.0f,
};

static struct {
	SDL_GLContext context;

	GLuint tex_id;
	GLuint pitch;
	GLint tex_w, tex_h;
	GLuint clip_w, clip_h;

	GLuint pixfmt;
	GLuint pixtype;
	GLuint bpp;

	double fps;
} g_video = { 0 };

SDL_Window *g_win;

#define LOAD_SYM(V,S) V = (decltype(V))GetProcAddress(g_retro.module, #S)
#define LOAD_RETRO_SYM(S) LOAD_SYM(g_retro.S, S)

void assert(bool cond) {
	if (!cond) throw;
}

static void refresh_vertex_data() {
	assert(g_video.tex_w);
	assert(g_video.tex_h);
	assert(g_video.clip_w);
	assert(g_video.clip_h);

	GLfloat *coords = g_texcoords;
	coords[1] = coords[5] = (float)g_video.clip_h / g_video.tex_h;
	coords[4] = coords[6] = (float)g_video.clip_w / g_video.tex_w;
}


static void resize_cb(SDL_Window *win, int w, int h) {
	glViewport(0, 0, w, h);
}


static void create_window(int width, int height) {
	g_win = SDL_CreateWindow("nanoarch", width, height, SDL_WINDOW_OPENGL);

	if (!g_win)
		throw("Failed to create window.");

	g_video.context = SDL_GL_CreateContext(g_win);
	SDL_GL_MakeCurrent(g_win, g_video.context);

	glewExperimental = GL_TRUE;
	if (glewInit() != GLEW_OK)
		throw("Failed to initialize glew");

	SDL_GL_SetSwapInterval(1);

	printf("GLSL Version: %s\n", glGetString(GL_SHADING_LANGUAGE_VERSION));

	glEnable(GL_TEXTURE_2D);

	//	refresh_vertex_data();

	resize_cb(g_win, width, height);
}

static void resize_to_aspect(double ratio, int sw, int sh, int *dw, int *dh) {
	*dw = sw;
	*dh = sh;

	if (ratio <= 0)
		ratio = (double)sw / sh;

	if ((float)sw / sh < 1)
		*dw = *dh * ratio;
	else
		*dh = *dw / ratio;
}

static void video_configure(const struct retro_game_geometry *geom, double fps) {
	int nwidth, nheight;

	resize_to_aspect(geom->aspect_ratio, geom->base_width * 1, geom->base_height * 1, &nwidth, &nheight);

	nwidth *= g_scale;
	nheight *= g_scale;

	if (!g_win)
		create_window(nwidth, nheight);

	if (g_video.tex_id)
		glDeleteTextures(1, &g_video.tex_id);

	g_video.tex_id = 0;

	if (!g_video.pixfmt)
		g_video.pixfmt = GL_UNSIGNED_SHORT_5_5_5_1;

	SDL_SetWindowSize(g_win, nwidth, nheight);

	glGenTextures(1, &g_video.tex_id);

	if (!g_video.tex_id)
		throw("Failed to create the video texture");

	g_video.pitch = geom->base_width * g_video.bpp;

	glBindTexture(GL_TEXTURE_2D, g_video.tex_id);

	//	glPixelStorei(GL_UNPACK_ALIGNMENT, s_video.pixfmt == GL_UNSIGNED_INT_8_8_8_8_REV ? 4 : 2);
	//	glPixelStorei(GL_UNPACK_ROW_LENGTH, s_video.pitch / s_video.bpp);

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, geom->max_width, geom->max_height, 0,
		g_video.pixtype, g_video.pixfmt, NULL);

	glBindTexture(GL_TEXTURE_2D, 0);

	g_video.tex_w = geom->max_width;
	g_video.tex_h = geom->max_height;
	g_video.clip_w = geom->base_width;
	g_video.clip_h = geom->base_height;
	
	g_video.fps = fps;

	refresh_vertex_data();
}


static bool video_set_pixel_format(unsigned format) {
	if (g_video.tex_id)
		throw("Tried to change pixel format after initialization.");

	switch (format) {
	case RETRO_PIXEL_FORMAT_0RGB1555:
		g_video.pixfmt = GL_UNSIGNED_SHORT_5_5_5_1;
		g_video.pixtype = GL_BGRA;
		g_video.bpp = sizeof(uint16_t);
		break;
	case RETRO_PIXEL_FORMAT_XRGB8888:
		g_video.pixfmt = GL_UNSIGNED_INT_8_8_8_8_REV;
		g_video.pixtype = GL_BGRA;
		g_video.bpp = sizeof(uint32_t);
		break;
	case RETRO_PIXEL_FORMAT_RGB565:
		g_video.pixfmt = GL_UNSIGNED_SHORT_5_6_5;
		g_video.pixtype = GL_RGB;
		g_video.bpp = sizeof(uint16_t);
		break;
	default:
		throw("Unknown pixel type %u", format);
	}

	return true;
}


static void video_refresh(const void *data, unsigned width, unsigned height, unsigned pitch) {
	if (g_video.clip_w != width || g_video.clip_h != height) {
		g_video.clip_h = height;
		g_video.clip_w = width;

		refresh_vertex_data();
	}

	glBindTexture(GL_TEXTURE_2D, g_video.tex_id);

	if (pitch != g_video.pitch) {
		g_video.pitch = pitch;
		glPixelStorei(GL_UNPACK_ROW_LENGTH, g_video.pitch / g_video.bpp);
	}

	if (data) {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
			g_video.pixtype, g_video.pixfmt, data);
	}
}


static void video_render() {
	glBindTexture(GL_TEXTURE_2D, g_video.tex_id);

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);

	glVertexPointer(2, GL_FLOAT, 0, g_vertex);
	glTexCoordPointer(2, GL_FLOAT, 0, g_texcoords);

	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}


static void video_deinit() {
	if (g_video.tex_id)
		glDeleteTextures(1, &g_video.tex_id);

	g_video.tex_id = 0;
}

static void core_video_refresh(const void *data, unsigned width, unsigned height, size_t pitch) {
	if (data)
		video_refresh(data, width, height, pitch);
}

static bool core_environment(unsigned cmd, void *data) {
	bool *bval;

	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: {
		return false;
		//struct retro_log_callback *cb = (struct retro_log_callback *)data;
		//cb->log = core_log;
		//break;
	}
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		bval = (bool *)data;
		*bval = true;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
		const enum retro_pixel_format *fmt = (enum retro_pixel_format *)data;

		if (*fmt > RETRO_PIXEL_FORMAT_RGB565)
			return false;

		return video_set_pixel_format(*fmt);
		//printf("Pixel format set to %d\n", *fmt);
		return true;
	}
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = ".";
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	default:
		printf("Unhandled env #%u\n", cmd);
		return false;
	}

	throw;
}


void core_input_poll()
{
	int n;
	const bool *b = SDL_GetKeyboardState(&n);

	int i;
	for (i = 0; g_binds[i].k || g_binds[i].rk; ++i)
		g_joy[g_binds[i].rk] = b[g_binds[i].k];
}

int16_t core_input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
	if (port || index || device != RETRO_DEVICE_JOYPAD)
		return 0;

	return g_joy[id];
}

struct {
	SDL_AudioDeviceID dev;
	SDL_AudioStream *stream;
	int samplerate;
} g_audio;

void audio_init(double samplerate)
{
	SDL_AudioSpec want;
	SDL_zero(want);
	want.format = SDL_AUDIO_S16;
	want.channels = 2;
	want.freq = samplerate;

	g_audio.dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want);
	g_audio.samplerate = samplerate;

	SDL_AudioSpec spec;
	spec.channels = 2;
	spec.freq = samplerate;
	spec.format = SDL_AUDIO_S16;

	g_audio.stream = SDL_CreateAudioStream(&spec, nullptr);
	SDL_BindAudioStream(g_audio.dev, g_audio.stream);
	SDL_ResumeAudioDevice(g_audio.dev);
}

size_t core_audio_sample_batch(const int16_t *data, size_t frames)
{
	SDL_PutAudioStreamData(g_audio.stream, data, frames * 4);
	return frames;
}

void core_audio_sample(int16_t left, int16_t right)
{
	int16_t data[] = { left, right };
	core_audio_sample_batch(data, 1);
}

void core_load()
{
	void (*set_environment)(retro_environment_t) = NULL;
	void (*set_video_refresh)(retro_video_refresh_t) = NULL;
	void (*set_input_poll)(retro_input_poll_t) = NULL;
	void (*set_input_state)(retro_input_state_t) = NULL;
	void (*set_audio_sample)(retro_audio_sample_t) = NULL;
	void (*set_audio_sample_batch)(retro_audio_sample_batch_t) = NULL;

	g_retro.module = LoadLibrary(L"C:\\Users\\creep\\Documents\\Games\\RetroArch-Win64\\cores\\mgba_libretro.dll");
	if (!g_retro.module) throw;

	LOAD_RETRO_SYM(retro_init);
	LOAD_RETRO_SYM(retro_deinit);
	LOAD_RETRO_SYM(retro_api_version);
	LOAD_RETRO_SYM(retro_get_system_info);
	LOAD_RETRO_SYM(retro_get_system_av_info);
	LOAD_RETRO_SYM(retro_set_controller_port_device);
	LOAD_RETRO_SYM(retro_reset);
	LOAD_RETRO_SYM(retro_run);
	LOAD_RETRO_SYM(retro_load_game);
	LOAD_RETRO_SYM(retro_unload_game);
	LOAD_RETRO_SYM(retro_serialize_size);
	LOAD_RETRO_SYM(retro_serialize);
	LOAD_RETRO_SYM(retro_unserialize);

	LOAD_SYM(set_environment, retro_set_environment);
	LOAD_SYM(set_video_refresh, retro_set_video_refresh);
	LOAD_SYM(set_input_poll, retro_set_input_poll);
	LOAD_SYM(set_input_state, retro_set_input_state);
	LOAD_SYM(set_audio_sample, retro_set_audio_sample);
	LOAD_SYM(set_audio_sample_batch, retro_set_audio_sample_batch);

	set_environment(core_environment);
	set_video_refresh(core_video_refresh);
	set_input_poll(core_input_poll);
	set_input_state(core_input_state);
	set_audio_sample(core_audio_sample);
	set_audio_sample_batch(core_audio_sample_batch);

	g_retro.retro_init();
}

void core_open_game()
{
	const char *filename = "C:\\Users\\creep\\Documents\\Games\\kirby\\Kirby's Dream Land (USA, Europe).gb";

	struct retro_system_av_info av = { 0 };
	struct retro_system_info system = { 0 };
	struct retro_game_info info = { filename, 0 };
	FILE *file;
	fopen_s(&file, filename, "rb");

	if (!file)
		goto libc_error;

	fseek(file, 0, SEEK_END);
	info.size = ftell(file);
	rewind(file);

	g_retro.retro_get_system_info(&system);

	if (!system.need_fullpath) {
		info.data = malloc(info.size);

		if (!info.data || !fread((void *)info.data, info.size, 1, file))
			goto libc_error;
	}

	if (!g_retro.retro_load_game(&info))
		throw("The core failed to load the content.");

	g_retro.retro_get_system_av_info(&av);

	video_configure(&av.geometry, av.timing.fps);
	audio_init(av.timing.sample_rate);

	return;

libc_error:
	throw("Failed to load content '%s': %d", filename, errno);
}

void core_unload()
{
	g_retro.retro_deinit();
	FreeLibrary(g_retro.module);
}

int main(int argc, char **argv)
{
	SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO);

	core_load();
	core_open_game();

	Uint64 time = 0;

	while (true) {
		SDL_Event e;
		while (SDL_PollEvent(&e))
		{
			switch (e.type) {
			case SDL_EVENT_QUIT:
				goto quit;
			}
		}

		Uint64 newTime = SDL_GetTicks();
		if ((newTime - time) >= 1000 / g_video.fps)
		{
			time = newTime;
			g_retro.retro_run();

			glClear(GL_COLOR_BUFFER_BIT);

			video_render();

			SDL_GL_SwapWindow(g_win);
		}
	}
quit:

	core_unload();

	SDL_Quit();
	return 0;
}
