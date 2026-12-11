/*
	Audio output for sound.cpp through SDL2 (POSIX, and Windows builds
	with SDL2).

	The device runs on SDL's audio thread and pulls finished samples; all
	emulation stays on the CPU thread. Without SDL2 (or without an audio
	device) there is no output, and sound.cpp keeps emulating silently, so
	programs still get their Sound Blaster interrupts.
*/

#include <stdint.h>
#include <stdio.h>

#ifdef HAVE_SDL2
#define SDL_MAIN_HANDLED
#include <SDL.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

static SDL_AudioDeviceID dev = 0;
static void (*pull_fn)(int16_t *out, int frames);

static void callback(void *, Uint8 *stream, int len)
{
	pull_fn((int16_t *)stream, len / 4);
}

/* audio libraries (ALSA in particular) print to stderr while SDL tries the
   drivers, which would land on the DOS screen in the terminal */
#ifdef _WIN32
static int quiet_begin(void) { return -1; }
static void quiet_end(int) {}
#else
static int quiet_begin(void)
{
	fflush(stderr);
	int saved = dup(2);
	int null = open("/dev/null", O_WRONLY | O_CLOEXEC);
	if(saved >= 0 && null >= 0) dup2(null, 2);
	if(null >= 0) close(null);
	return saved;
}

static void quiet_end(int saved)
{
	if(saved >= 0) {
		fflush(stderr);
		dup2(saved, 2);
		close(saved);
	}
}
#endif

static bool open_device(int rate, void (*pull)(int16_t *out, int frames));

bool w32_audio_open(int rate, void (*pull)(int16_t *out, int frames))
{
	int saved = quiet_begin();
	bool ok = open_device(rate, pull);
	quiet_end(saved);
	return ok;
}

static bool open_device(int rate, void (*pull)(int16_t *out, int frames))
{
	SDL_SetMainReady();
	if(SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
		return false;
	}
	pull_fn = pull;
	SDL_AudioSpec want, have;
	SDL_zero(want);
	want.freq = rate;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 1024;
	want.callback = callback;
	/* SDL converts to whatever the device wants */
	dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if(dev == 0) {
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		return false;
	}
	SDL_PauseAudioDevice(dev, 0);
	return true;
}

void w32_audio_close(void)
{
	if(dev != 0) {
		int saved = quiet_begin();
		SDL_CloseAudioDevice(dev);
		dev = 0;
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		quiet_end(saved);
	}
}

#else

bool w32_audio_open(int rate, void (*pull)(int16_t *out, int frames))
{
	(void)rate;
	(void)pull;
	return false;
}

void w32_audio_close(void)
{
}

#endif
