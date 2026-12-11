// CLEO 5's audio streams (0AAC-0AC5, 2500-250C) on the game's own libraries: mpg123 decodes MP3, WAV is read here, and
// OpenAL (the game's context) plays them, a few buffers ahead, refilled every frame. Volume, speed, 3D decay and the
// inside-the-source blend follow CLEO 5's CAudioStream and C3DAudioStream; 3D streams are placed relative to the camera.
// shortcut: MP3 and PCM WAV only (the game has no OGG decoder) and no URLs; bring a decoder in to play more
#include "cleo_api.h"
#include "utils.h"
#include "xdl.h"
#include "plus/game.h"
#include "plus/plus.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include <unistd.h>

namespace cleo
{
	std::string ReadPath(Thread t, const char *workDir);	// cleo5.cpp

	namespace audio
	{
		using plus::g;
		using plus::V3;
		using plus::RwMatrix;

		const uint8_t TYPE_AUDIO = 0x12;
		enum { AL_SOURCE_RELATIVE = 0x202, AL_PITCH = 0x1003, AL_POSITION = 0x1004, AL_GAIN = 0x100A,
			   AL_SOURCE_STATE = 0x1010, AL_PLAYING = 0x1012, AL_BUFFERS_QUEUED = 0x1015, AL_BUFFERS_PROCESSED = 0x1016,
			   AL_ROLLOFF_FACTOR = 0x1021, AL_FORMAT_MONO16 = 0x1101, AL_FORMAT_STEREO16 = 0x1103 };
		struct
		{
			void *(*alcGetCurrentContext)();
			void (*alGenSources)(int, unsigned *), (*alDeleteSources)(int, const unsigned *);
			void (*alGenBuffers)(int, unsigned *), (*alDeleteBuffers)(int, const unsigned *);
			void (*alBufferData)(unsigned, int, const void *, int, int);
			void (*alSourceQueueBuffers)(unsigned, int, const unsigned *), (*alSourceUnqueueBuffers)(unsigned, int, unsigned *);
			void (*alGetSourcei)(unsigned, int, int *), (*alSourcei)(unsigned, int, int);
			void (*alSourcef)(unsigned, int, float), (*alSource3f)(unsigned, int, float, float, float);
			void (*alSourcePlay)(unsigned), (*alSourcePause)(unsigned), (*alSourceStop)(unsigned);
			int (*mpg123_init)();
			void *(*mpg123_new)(const char *, int *);
			int (*mpg123_open)(void *, const char *), (*mpg123_close)(void *);
			void (*mpg123_delete)(void *);
			int (*mpg123_getformat)(void *, long *, int *, int *), (*mpg123_format_none)(void *);
			int (*mpg123_format)(void *, long, int, int), (*mpg123_scan)(void *);
			int (*mpg123_read)(void *, void *, size_t, size_t *);
			int64_t (*mpg123_length)(void *), (*mpg123_seek)(void *, int64_t, int);
			float (*musicMaster)(void *), (*sfxMaster)(void *), (*sfxFader)(void *);
			void *hardware;
			uint8_t *userPause, *codePause;
			uint32_t *timeNonClipped, *prevTimeNonClipped;
			float *timeScale;
		} f;
		bool ready;

		enum { Stopped = -1, PlayingInactive, Playing, Paused };
		enum { None, SoundEffect, Music, UserInterface };

		// a value moving to a target over time (CInterpolatedValue)
		struct Smooth
		{
			float from = 1, to = 1, time = 0, total = 0;
			float value() const { return total > 0 ? from + (to - from) * std::min(time / total, 1.0f) : to; }
			void set(float v, float seconds) { from = value(); to = v; time = 0; total = std::max(seconds, 0.0f); }
			void update(float dt) { if (total > 0 && (time += dt) >= total) total = 0; }
			void finish() { from = to; total = 0; }
		};

		const int kBuffers = 4, kFrames = 8192;
		struct Stream
		{
			std::string path;
			bool in3d = false, loop = false, ended = false;
			int state = Paused, type = SoundEffect;
			Smooth speed, volume;
			// decoder
			void *mp3 = NULL;
			FILE *wav = NULL;
			long dataStart = 0, dataBytes = 0;
			int rate = 44100, channels = 2;
			int64_t frames = 0, decoded = 0;	// total, and decoded so far
			// OpenAL
			unsigned source = 0, buffers[kBuffers] = {};
			int64_t queuedFrames[kBuffers] = {}, played = 0;	// frames in each queued buffer; finished ones
			int head = 0, queued = 0;
			// 3D
			float radius = 0.5f;
			int hostType = 0, host = -1;	// TYPE_PED/VEHICLE/OBJECT with its script handle, or 0 for a point
			V3 offset{ 0, 0, 0 }, position{ 0, 0, 0 };
			bool placed = false;

			~Stream()
			{
				if (source) { f.alSourceStop(source); f.alDeleteSources(1, &source); f.alDeleteBuffers(kBuffers, buffers); }
				if (mp3) { f.mpg123_close(mp3); f.mpg123_delete(mp3); }
				if (wav) fclose(wav);
			}
		};
		std::set<Stream *> streams;
		bool paused;
		float timeStep = 0.02f, masterSpeed = 1, masterSfx = 1, masterMusic = 1;
		V3 camPos{ 0, 0, 0 }, camRight{ 1, 0, 0 }, camForward{ 0, 1, 0 }, camUp{ 0, 0, 1 };

		bool OpenWav(Stream *s)
		{
			char id[4];
			uint32_t size;
			if (fread(id, 1, 4, s->wav) != 4 || memcmp(id, "RIFF", 4) || fseek(s->wav, 4, SEEK_CUR) ||
				fread(id, 1, 4, s->wav) != 4 || memcmp(id, "WAVE", 4)) return false;
			int bits = 0;
			while (fread(id, 1, 4, s->wav) == 4 && fread(&size, 4, 1, s->wav) == 1)
			{
				if (!memcmp(id, "fmt ", 4))
				{
					uint16_t fmt[8] = {};
					if (fread(fmt, 1, std::min<uint32_t>(size, 16), s->wav) < 16) return false;
					if (fmt[0] != 1) return false;	// PCM only
					s->channels = fmt[1];
					s->rate = int(fmt[2] | uint32_t(fmt[3]) << 16);
					bits = fmt[7];
					fseek(s->wav, long(size) - 16 + (size & 1), SEEK_CUR);
				}
				else if (!memcmp(id, "data", 4))
				{
					s->dataStart = ftell(s->wav);
					s->dataBytes = long(size);
					break;
				}
				else fseek(s->wav, long(size + (size & 1)), SEEK_CUR);
			}
			if (bits != 16 || s->channels < 1 || s->channels > 2 || !s->dataStart) return false;
			s->frames = s->dataBytes / (2 * s->channels);
			return true;
		}

		bool OpenMp3(Stream *s)
		{
			int err = 0, enc = 0;
			long rate = 0;
			if (!(s->mp3 = f.mpg123_new(NULL, &err))) return false;
			if (f.mpg123_open(s->mp3, s->path.c_str()) != 0 || f.mpg123_getformat(s->mp3, &rate, &s->channels, &enc) != 0) return false;
			f.mpg123_format_none(s->mp3);
			f.mpg123_format(s->mp3, rate, s->channels, 0xD0);	// signed 16
			f.mpg123_scan(s->mp3);	// an exact length
			s->rate = int(rate);
			s->frames = std::max<int64_t>(f.mpg123_length(s->mp3), 0);
			return s->channels == 1 || s->channels == 2;
		}

		// Decodes up to kFrames frames (mono for 3D); 0 at the end
		int Decode(Stream *s, int16_t *out)
		{
			static int16_t tmp[kFrames * 2];
			size_t bytes = 0;
			int16_t *dst = s->in3d && s->channels == 2 ? tmp : out;
			if (s->mp3)
			{
				while (bytes < sizeof(int16_t) * kFrames * s->channels)
				{
					size_t done = 0;
					int r = f.mpg123_read(s->mp3, cast<uint8_t *>(dst) + bytes, sizeof(int16_t) * kFrames * s->channels - bytes, &done);
					bytes += done;
					if (r != 0 && r != -11) break;	// done or an error; -11 is a new format
				}
			}
			else
			{
				long left = s->dataStart + s->dataBytes - ftell(s->wav);
				bytes = fread(dst, 1, size_t(std::max(0L, std::min(left, long(sizeof(int16_t) * kFrames * s->channels)))), s->wav);
			}
			int n = int(bytes / (sizeof(int16_t) * s->channels));
			if (dst == tmp) for (int i = 0; i < n; i++) out[i] = int16_t((tmp[2 * i] + tmp[2 * i + 1]) / 2);
			return n;
		}

		void Seek(Stream *s, int64_t frame)
		{
			frame = std::clamp<int64_t>(frame, 0, s->frames);
			if (s->mp3) f.mpg123_seek(s->mp3, frame, SEEK_SET);
			else fseek(s->wav, s->dataStart + long(frame * 2 * s->channels), SEEK_SET);
			s->decoded = s->played = frame;
			s->ended = false;
			// drop what's queued
			f.alSourceStop(s->source);
			for (; s->queued; s->queued--, s->head = (s->head + 1) % kBuffers)
				f.alSourceUnqueueBuffers(s->source, 1, &s->buffers[s->head]);
		}

		// Queues decoded buffers into free ones; a looping stream starts over at its end
		void Fill(Stream *s)
		{
			int done = 0;
			f.alGetSourcei(s->source, AL_BUFFERS_PROCESSED, &done);
			for (; done > 0 && s->queued; done--, s->queued--, s->head = (s->head + 1) % kBuffers)
			{
				f.alSourceUnqueueBuffers(s->source, 1, &s->buffers[s->head]);
				s->played += s->queuedFrames[s->head];
			}
			static int16_t pcm[kFrames * 2];
			while (s->queued < kBuffers && !s->ended)
			{
				int n = Decode(s, pcm);
				if (!n && s->loop && s->decoded)
				{	// the decoder starts over; what's queued plays on
					if (s->mp3) f.mpg123_seek(s->mp3, 0, SEEK_SET);
					else fseek(s->wav, s->dataStart, SEEK_SET);
					n = Decode(s, pcm);
				}
				if (!n) { s->ended = true; break; }
				int slot = (s->head + s->queued) % kBuffers;
				int channels = s->in3d ? 1 : s->channels;
				f.alBufferData(s->buffers[slot], channels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16, pcm, n * 2 * channels, s->rate);
				f.alSourceQueueBuffers(s->source, 1, &s->buffers[slot]);
				s->queuedFrames[slot] = n;
				s->decoded += n;
				s->queued++;
			}
		}

		Stream *Create(const std::string &path, bool in3d)
		{
			if (!ready || !f.alcGetCurrentContext()) { utils::log("CLEO: audio is not ready; '%s' not loaded", path.c_str()); return NULL; }
			if (access(path.c_str(), R_OK)) { utils::log("CLEO: audio '%s' not found", path.c_str()); return NULL; }
			Stream *s = new Stream;
			s->path = path;
			s->in3d = in3d;
			std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			bool ok = ext == ".wav" ? (s->wav = fopen(path.c_str(), "rb")) && OpenWav(s) : OpenMp3(s);
			if (ok)
			{
				f.alGenSources(1, &s->source);
				f.alGenBuffers(kBuffers, s->buffers);
				ok = s->source && s->buffers[kBuffers - 1];
			}
			if (!ok)
			{
				utils::log("CLEO: audio '%s' can't be played (MP3 and 16-bit PCM WAV only)", path.c_str());
				delete s;
				return NULL;
			}
			f.alSourcei(s->source, AL_SOURCE_RELATIVE, 1);
			f.alSourcef(s->source, AL_ROLLOFF_FACTOR, 0);	// distance is in the gain, as CLEO 5 does it
			f.alSource3f(s->source, AL_POSITION, 0, 0, 0);
			if (in3d) f.alSourcef(s->source, AL_GAIN, 0);
			streams.insert(s);
			return s;
		}

		// ---- the frame ----

		static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
		static V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		static double Decay(float radius, float distance) { return exp(-0.013 * pow(std::max(distance - radius, 0.0f), 1.4)); }

		void UpdatePosition(Stream *s)
		{
			V3 prev = s->position;
			if (s->hostType)
			{
				void *e = s->hostType == TYPE_PED ? g.GetPed(s->host) : s->hostType == TYPE_VEHICLE ? g.GetVehicle(s->host) : g.GetObject(s->host);
				if (!e) { s->hostType = 0; s->placed = false; s->state = Stopped; return; }	// the host is gone
				RwMatrix *m = plus::At<RwMatrix *>(e, plus::off::Matrix);
				V3 o = s->offset, p = plus::Pos(e);
				s->position = m ? V3{ p.x + m->right.x * o.x + m->up.x * o.y + m->at.x * o.z, p.y + m->right.y * o.x + m->up.y * o.y + m->at.y * o.z,
									  p.z + m->right.z * o.x + m->up.z * o.y + m->at.z * o.z } : p;
			}
			else s->position = s->offset;
			s->placed = Dot(prev, prev) > 0;
		}

		float Volume(Stream *s, float &inFactor, V3 &dir)
		{
			float vol = s->type == Music ? masterMusic : s->type == None ? 1 : masterSfx;
			uint8_t *cam = g.camera;
			if (!s->in3d)
			{
				if (s->type == SoundEffect) vol *= f.sfxFader(f.hardware);
				if (s->type == Music && cam[plus::off::WideScreen]) vol *= 0.25f;
				return vol * s->volume.value();
			}
			if (!s->placed) return 0;
			V3 rel = Sub(s->position, camPos);
			float distance = sqrtf(Dot(rel, rel));
			dir = distance > 0 ? V3{ rel.x / distance, rel.y / distance, rel.z / distance } : camForward;
			inFactor = float(Decay(s->radius * 5, distance * 5));
			vol *= 0.5f * float(Decay(s->radius, distance));
			float facing = 0.6f + 0.4f * Dot(camForward, dir);
			vol *= facing + (1 - facing) * inFactor;
			if (s->type != UserInterface) vol *= 1 - std::clamp(plus::At<float>(cam, plus::off::FadeAlpha) / 255.0f, 0.0f, 1.0f);
			if (s->type == Music && cam[plus::off::WideScreen]) vol *= 0.25f;
			return vol * s->volume.value();
		}

		void Process(Stream *s)
		{
			if (s->in3d) UpdatePosition(s);
			int st = 0;
			if (s->state == PlayingInactive)
			{
				Fill(s);
				if (s->queued) { f.alSourcePlay(s->source); s->state = Playing; }
				else s->state = Stopped;
			}
			else if (s->state == Playing)
			{
				Fill(s);
				f.alGetSourcei(s->source, AL_SOURCE_STATE, &st);
				if (st != AL_PLAYING)
				{
					if (s->queued) f.alSourcePlay(s->source);	// ran dry for a moment
					else s->state = Stopped;
				}
			}
			float prevSpeed = s->speed.value();
			s->speed.update(timeStep);
			s->volume.update(timeStep);
			if (prevSpeed > 0 && s->speed.value() <= 0 && s->state == Playing) { f.alSourcePause(s->source); s->state = Paused; }
			if (s->state != Playing) return;
			float inFactor = 0;
			V3 dir = camForward;
			f.alSourcef(s->source, AL_GAIN, Volume(s, inFactor, dir));
			float master = s->type == SoundEffect || (s->type == Music && (s->in3d || !g.camera[plus::off::WideScreen])) ? masterSpeed : 1;
			f.alSourcef(s->source, AL_PITCH, std::clamp(s->speed.value() * master, 0.01f, 8.0f));
			if (s->in3d)
			{
				// toward the source, blended to straight ahead inside it; OpenAL looks down -z with +y up
				float sign = Dot(camForward, dir) > 0 ? 1.0f : -1.0f;
				V3 d{ dir.x + (camForward.x * sign - dir.x) * inFactor, dir.y + (camForward.y * sign - dir.y) * inFactor,
					  dir.z + (camForward.z * sign - dir.z) * inFactor };
				f.alSource3f(s->source, AL_POSITION, Dot(d, camRight), Dot(d, camUp), -Dot(d, camForward));
			}
		}

		void Pause(Stream *s) { if (s->state == Playing) { f.alSourcePause(s->source); s->state = PlayingInactive; } }

		void OnFrame()
		{
			if (!ready || streams.empty()) return;
			if (*f.userPause || *f.codePause)	// menus
			{
				if (!paused) { paused = true; for (Stream *s : streams) Pause(s); }
				return;
			}
			paused = false;
			timeStep = 0.001f * float(*f.timeNonClipped - *f.prevTimeNonClipped);
			masterSpeed = *f.timeScale;
			masterSfx = f.sfxMaster(f.hardware) * 0.5f;
			masterMusic = f.musicMaster(f.hardware) * 0.5f;
			if (RwMatrix *m = plus::At<RwMatrix *>(g.camera, plus::off::Matrix))
			{
				camPos = m->pos;
				camRight = m->right;
				camForward = m->up;	// RW's up is the game's forward
				camUp = m->at;
			}
			for (Stream *s : streams) Process(s);
		}

		void Clear()
		{
			for (Stream *s : streams) { ForgetHandle(ToHandle(s)); delete s; }
			streams.clear();
		}

		// ---- opcodes ----

		Stream *Get(Thread t)
		{
			uint32_t h = uint32_t(GetInt(t));
			Stream *s = HandleType(h) == TYPE_AUDIO ? cast<Stream *>(FromHandle(h)) : NULL;
			if (h && !streams.count(s)) { utils::log("CLEO: 0x%08X is no audio stream", h); return NULL; }
			return s;
		}
		float Length(Stream *s) { return s && s->rate ? float(s->frames) / float(s->rate) : 0; }
		float Progress(Stream *s)
		{
			if (!s || !s->frames) return 0;
			int offset = 0;
			if (s->queued) f.alGetSourcei(s->source, 0x1025, &offset);	// AL_SAMPLE_OFFSET into the queue
			return std::clamp(float((s->played + offset) % s->frames) / float(s->frames), 0.0f, 1.0f);	// a loop wraps
		}
		void SetProgress(Stream *s, float value)
		{
			if (s->state == Stopped) s->state = Paused;
			bool playing = s->state == Playing;
			Seek(s, int64_t(std::clamp(value, 0.0f, 1.0f) * float(s->frames)));
			if (playing) s->state = PlayingInactive;
		}
		void Play(Stream *s)
		{
			if (s->state == Stopped) Seek(s, 0);
			if (s->state == Paused && s->queued) { f.alSourcePlay(s->source); s->state = Playing; return; }
			s->state = PlayingInactive;
		}
		OpcodeResult Load(Thread t, bool in3d)
		{
			Stream *s = Create(ReadPath(t, NULL), in3d);
			SetInt(t, s ? int32_t(ToHandle(s, sizeof(Stream), TYPE_AUDIO)) : 0);
			SetCondition(t, s != NULL);
			return OR_CONTINUE;
		}

		OpcodeResult LOAD_AUDIO_STREAM(Thread t) { return Load(t, false); }		// 0AAC
		OpcodeResult LOAD_3D_AUDIO_STREAM(Thread t) { return Load(t, true); }		// 0AC1
		OpcodeResult SET_AUDIO_STREAM_STATE(Thread t)		// 0AAD: stop, play, pause, resume
		{
			Stream *s = Get(t);
			int action = GetInt(t);
			if (!s) return OR_CONTINUE;
			if (action == 0) { f.alSourceStop(s->source); s->state = Stopped; s->speed.finish(); s->volume.finish(); }
			else if (action == 1 || action == 3) Play(s);
			else if (action == 2 && s->state == Playing) { f.alSourcePause(s->source); s->state = Paused; }
			else if (action == 2 && s->state == PlayingInactive) s->state = Paused;
			return OR_CONTINUE;
		}
		OpcodeResult REMOVE_AUDIO_STREAM(Thread t)		// 0AAE
		{
			uint32_t h = uint32_t(GetInt(t));
			Stream *s = HandleType(h) == TYPE_AUDIO ? cast<Stream *>(FromHandle(h)) : NULL;
			if (streams.erase(s)) { ForgetHandle(h); delete s; }
			return OR_CONTINUE;
		}
		OpcodeResult GET_AUDIO_STREAM_LENGTH(Thread t) { SetInt(t, int32_t(Length(Get(t)))); return OR_CONTINUE; }	// 0AAF
		OpcodeResult GET_AUDIO_STREAM_STATE(Thread t)		// 0AB9
		{
			Stream *s = Get(t);
			SetInt(t, !s ? Stopped : s->state == PlayingInactive ? Playing : s->state);
			return OR_CONTINUE;
		}
		OpcodeResult GET_AUDIO_STREAM_VOLUME(Thread t) { Stream *s = Get(t); SetFloat(t, s ? s->volume.value() : 0); return OR_CONTINUE; }	// 0ABB
		OpcodeResult SET_AUDIO_STREAM_VOLUME(Thread t) { Stream *s = Get(t); float v = GetFloat(t); if (s) s->volume.set(std::max(v, 0.0f), 0); return OR_CONTINUE; }	// 0ABC
		OpcodeResult SET_AUDIO_STREAM_LOOPED(Thread t) { Stream *s = Get(t); bool v = GetInt(t) != 0; if (s) s->loop = v; return OR_CONTINUE; }	// 0AC0
		OpcodeResult SET_PLAY_3D_AUDIO_STREAM_AT_COORDS(Thread t)	// 0AC2
		{
			Stream *s = Get(t);
			V3 p;
			p.x = GetFloat(t); p.y = GetFloat(t); p.z = GetFloat(t);
			if (s) { s->hostType = 0; s->offset = p; }
			return OR_CONTINUE;
		}
		OpcodeResult AtHost(Thread t, int type)				// 0AC3-0AC5
		{
			Stream *s = Get(t);
			int handle = GetInt(t);
			if (s) { s->hostType = type; s->host = handle; s->offset = { 0, 0, 0 }; }
			return OR_CONTINUE;
		}
		OpcodeResult SET_PLAY_3D_AUDIO_STREAM_AT_OBJECT(Thread t) { return AtHost(t, TYPE_OBJECT); }
		OpcodeResult SET_PLAY_3D_AUDIO_STREAM_AT_CHAR(Thread t) { return AtHost(t, TYPE_PED); }
		OpcodeResult SET_PLAY_3D_AUDIO_STREAM_AT_CAR(Thread t) { return AtHost(t, TYPE_VEHICLE); }
		OpcodeResult IS_AUDIO_STREAM_PLAYING(Thread t)		// 2500
		{
			Stream *s = Get(t);
			SetCondition(t, s && (s->state == Playing || s->state == PlayingInactive));
			return OR_CONTINUE;
		}
		OpcodeResult GET_AUDIO_STREAM_DURATION(Thread t)	// 2501: at its speed
		{
			Stream *s = Get(t);
			SetFloat(t, !s ? 0 : s->speed.value() <= 0 ? FLT_MAX : Length(s) / s->speed.value());
			return OR_CONTINUE;
		}
		OpcodeResult GET_AUDIO_STREAM_SPEED(Thread t) { Stream *s = Get(t); SetFloat(t, s ? s->speed.value() : 0); return OR_CONTINUE; }	// 2502
		OpcodeResult SetSpeed(Thread t, bool timed)			// 2503, 2505
		{
			Stream *s = Get(t);
			float v = GetFloat(t), seconds = timed ? 0.001f * float(GetInt(t)) : 0;
			if (!s) return OR_CONTINUE;
			if (v > 0 && seconds > 0) Play(s);
			s->speed.set(std::max(v, 0.0f), seconds);
			return OR_CONTINUE;
		}
		OpcodeResult SET_AUDIO_STREAM_SPEED(Thread t) { return SetSpeed(t, false); }
		OpcodeResult SET_AUDIO_STREAM_SPEED_WITH_TRANSITION(Thread t) { return SetSpeed(t, true); }
		OpcodeResult SET_AUDIO_STREAM_VOLUME_WITH_TRANSITION(Thread t)	// 2504
		{
			Stream *s = Get(t);
			float v = GetFloat(t), seconds = 0.001f * float(GetInt(t));
			if (s) s->volume.set(std::max(v, 0.0f), seconds);
			return OR_CONTINUE;
		}
		OpcodeResult SET_AUDIO_STREAM_SOURCE_SIZE(Thread t) { Stream *s = Get(t); float r = GetFloat(t); if (s) s->radius = std::max(r, 0.01f); return OR_CONTINUE; }	// 2506
		OpcodeResult GET_AUDIO_STREAM_PROGRESS(Thread t) { SetFloat(t, Progress(Get(t))); return OR_CONTINUE; }	// 2507
		OpcodeResult SET_AUDIO_STREAM_PROGRESS(Thread t) { Stream *s = Get(t); float v = GetFloat(t); if (s) SetProgress(s, v); return OR_CONTINUE; }	// 2508
		OpcodeResult GET_AUDIO_STREAM_TYPE(Thread t) { Stream *s = Get(t); SetInt(t, s ? s->type : None); return OR_CONTINUE; }	// 2509
		OpcodeResult SET_AUDIO_STREAM_TYPE(Thread t)		// 250A
		{
			Stream *s = Get(t);
			int v = GetInt(t);
			if (s) s->type = v >= SoundEffect && v <= UserInterface ? v : None;
			return OR_CONTINUE;
		}
		OpcodeResult GET_AUDIO_STREAM_PROGRESS_SECONDS(Thread t) { Stream *s = Get(t); SetFloat(t, Progress(s) * Length(s)); return OR_CONTINUE; }	// 250B
		OpcodeResult SET_AUDIO_STREAM_PROGRESS_SECONDS(Thread t)	// 250C
		{
			Stream *s = Get(t);
			float v = GetFloat(t), len = Length(s);
			if (s) SetProgress(s, len > 0 ? v / len : 0);
			return OR_CONTINUE;
		}

		template <typename T> bool Sym(void *lib, T &out, const char *name)
		{
			out = cast<T>(xdl_sym(lib, name, NULL));
			if (!out) out = cast<T>(xdl_dsym(lib, name, NULL));
			if (!out) utils::log("CLEO: audio: %s not found", name);
			return out != NULL;
		}
	}

	void AudioFrame() { audio::OnFrame(); }
	void ResetAudio() { audio::Clear(); }

	void RegisterAudio(void *game)
	{
		using namespace audio;
		void *al = xdl_open("libopenal.so", XDL_DEFAULT), *mp3 = xdl_open("libVendor_mpg123.so", XDL_DEFAULT);
		bool ok = al && mp3;
		#define AL(n) ok &= Sym(al, f.n, #n)
		#define MP(n) ok &= Sym(mp3, f.n, #n)
		if (ok)
		{
			AL(alcGetCurrentContext); AL(alGenSources); AL(alDeleteSources); AL(alGenBuffers); AL(alDeleteBuffers);
			AL(alBufferData); AL(alSourceQueueBuffers); AL(alSourceUnqueueBuffers); AL(alGetSourcei); AL(alSourcei);
			AL(alSourcef); AL(alSource3f); AL(alSourcePlay); AL(alSourcePause); AL(alSourceStop);
			MP(mpg123_init); MP(mpg123_new); MP(mpg123_open); MP(mpg123_close); MP(mpg123_delete); MP(mpg123_getformat);
			MP(mpg123_format_none); MP(mpg123_format); MP(mpg123_scan); MP(mpg123_read); MP(mpg123_length); MP(mpg123_seek);
		}
		#undef AL
		#undef MP
		ok &= Sym(game, f.musicMaster, "_ZN16CAEAudioHardware27GetMusicMasterScalingFactorEv");
		ok &= Sym(game, f.sfxMaster, "_ZN16CAEAudioHardware29GetEffectsMasterScalingFactorEv");
		ok &= Sym(game, f.sfxFader, "_ZN16CAEAudioHardware28GetEffectsFaderScalingFactorEv");
		ok &= Sym(game, f.hardware, "AEAudioHardware");
		ok &= Sym(game, f.userPause, "_ZN6CTimer11m_UserPauseE");
		ok &= Sym(game, f.codePause, "_ZN6CTimer11m_CodePauseE");
		ok &= Sym(game, f.timeNonClipped, "_ZN6CTimer32m_snTimeInMillisecondsNonClippedE");
		ok &= Sym(game, f.prevTimeNonClipped, "_ZN6CTimer40m_snPreviousTimeInMillisecondsNonClippedE");
		ok &= Sym(game, f.timeScale, "_ZN6CTimer13ms_fTimeScaleE");
		if (al) xdl_close(al);
		if (mp3) xdl_close(mp3);
		if (!ok) { utils::log("CLEO: audio streams: off"); return; }
		f.mpg123_init();
		ready = true;
		const struct { uint16_t op; OpcodeResult (*h)(Thread); } ops[] = {
			{ 0x0AAC, LOAD_AUDIO_STREAM }, { 0x0AAD, SET_AUDIO_STREAM_STATE }, { 0x0AAE, REMOVE_AUDIO_STREAM },
			{ 0x0AAF, GET_AUDIO_STREAM_LENGTH }, { 0x0AB9, GET_AUDIO_STREAM_STATE }, { 0x0ABB, GET_AUDIO_STREAM_VOLUME },
			{ 0x0ABC, SET_AUDIO_STREAM_VOLUME }, { 0x0AC0, SET_AUDIO_STREAM_LOOPED }, { 0x0AC1, LOAD_3D_AUDIO_STREAM },
			{ 0x0AC2, SET_PLAY_3D_AUDIO_STREAM_AT_COORDS }, { 0x0AC3, SET_PLAY_3D_AUDIO_STREAM_AT_OBJECT },
			{ 0x0AC4, SET_PLAY_3D_AUDIO_STREAM_AT_CHAR }, { 0x0AC5, SET_PLAY_3D_AUDIO_STREAM_AT_CAR },
			{ 0x2500, IS_AUDIO_STREAM_PLAYING }, { 0x2501, GET_AUDIO_STREAM_DURATION }, { 0x2502, GET_AUDIO_STREAM_SPEED },
			{ 0x2503, SET_AUDIO_STREAM_SPEED }, { 0x2504, SET_AUDIO_STREAM_VOLUME_WITH_TRANSITION },
			{ 0x2505, SET_AUDIO_STREAM_SPEED_WITH_TRANSITION }, { 0x2506, SET_AUDIO_STREAM_SOURCE_SIZE },
			{ 0x2507, GET_AUDIO_STREAM_PROGRESS }, { 0x2508, SET_AUDIO_STREAM_PROGRESS }, { 0x2509, GET_AUDIO_STREAM_TYPE },
			{ 0x250A, SET_AUDIO_STREAM_TYPE }, { 0x250B, GET_AUDIO_STREAM_PROGRESS_SECONDS },
			{ 0x250C, SET_AUDIO_STREAM_PROGRESS_SECONDS } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		utils::log("CLEO: audio streams: on (MP3, WAV)");
	}
}
