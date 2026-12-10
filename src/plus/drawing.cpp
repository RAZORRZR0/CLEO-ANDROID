// CLEO+'s drawing opcodes: textures and text queued for one of 11 points of the frame's 2D drawing, CLEO radar
// blips, models loaded from a .dff/.txd ("special models") and models drawn on a ped's bone or on an object.
#include "game.h"
#include <cmath>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

namespace cleo::plus
{
	static uint8_t *rsGlobal;
	static float ScreenW() { return float(At<int>(rsGlobal, 0x8)); }
	static float ScreenH() { return float(At<int>(rsGlobal, 0xc)); }
	static void FixAspectRatio(float &x, float &y)	// as Screen.cpp's
	{
		x /= ScreenW() / (ScreenH() * 1.33333333f);
		y /= 1.07142857f;
	}

	// -- RenderWare and the game's 2D
	enum { RS_TEXTURERASTER = 1, RS_TEXTUREADDRESS = 2, RS_TEXTUREPERSPECTIVE = 5, RS_ZTESTENABLE = 6, RS_SHADEMODE = 7,
		   RS_ZWRITEENABLE = 8, RS_TEXTUREFILTER = 9, RS_SRCBLEND = 10, RS_DESTBLEND = 11, RS_VERTEXALPHAENABLE = 12,
		   RS_FOGENABLE = 14, RS_ALPHATESTFUNCTION = 29 };
	enum { PRIM_TRISTRIP = 4, PRIM_TRIFAN = 5 };
	static void (*RenderStateSet)(int, intptr_t);
	static void (*Im2DRenderPrimitive)(int, void *, int);
	static void (*SetVertices8)(float, float, float, float, float, float, float, float, const uint32_t &, const uint32_t &,
								const uint32_t &, const uint32_t &);
	static void (*SetVerticesN)(int, float *, float *, const uint32_t &);
	static uint8_t *spriteVertices;		// CSprite2d::maVertices: 8 of RwOpenGLVertex, 28 bytes as PC's D3D9 one
	static float *nearScreenZ, *recipNearClip;

	struct Sprite
	{
		void *raster;
		float ax, ay, bx, by, angle, depth;
		uint32_t rgba;
		std::vector<float> mask;		// x, y pairs, in pixels
	};
	struct Print
	{
		std::vector<uint16_t> text;
		float x, y, w, h, wrap;
		bool fixAR, prop, justify, background;
		uint8_t style, align, outline, shadow;
		uint32_t color, dropColor, backColor;
	};
	enum { kDrawEvents = 11, kAfterFade = 10 };	// BeforeDrawing, AfterDrawing, BeforeHud ... BeforeBlips, AfterBlips, AfterFade
	static std::vector<Sprite> sprites[kDrawEvents];
	static std::vector<Print> prints[kDrawEvents];
	static uint32_t Rgba(int r, int g, int b, int a) { return uint32_t(r & 0xff) | (g & 0xff) << 8 | (b & 0xff) << 16 | uint32_t(a & 0xff) << 24; }

	struct MaskVertex { float x, y, z, rhw; uint32_t color; float u, v; };
	static MaskVertex maskVertices[128];
	static void DrawSprites(std::vector<Sprite> &list)
	{
		static float uv[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
		for (Sprite &s : list)
		{
			int maskCount = int(s.mask.size() / 2);
			if (maskCount > 0)
			{
				RenderStateSet(RS_TEXTURERASTER, 0);
				RenderStateSet(RS_SRCBLEND, 5);
				RenderStateSet(RS_DESTBLEND, 6);
				RenderStateSet(RS_FOGENABLE, 0);
				RenderStateSet(RS_TEXTUREFILTER, 2);
				RenderStateSet(RS_SHADEMODE, 1);
				RenderStateSet(RS_ZTESTENABLE, 0);
				RenderStateSet(RS_ZWRITEENABLE, 1);
				RenderStateSet(RS_VERTEXALPHAENABLE, 1);
				RenderStateSet(RS_ALPHATESTFUNCTION, 8);
				for (int i = 0; i < maskCount; i++)
					maskVertices[i] = { s.mask[i * 2], s.mask[i * 2 + 1], *nearScreenZ + s.depth, *recipNearClip, 0, 0, 0 };
				RenderStateSet(RS_TEXTURERASTER, intptr_t(s.raster));
				Im2DRenderPrimitive(PRIM_TRISTRIP, maskVertices, maskCount);
				RenderStateSet(RS_ZTESTENABLE, 1);
				RenderStateSet(RS_ZWRITEENABLE, 0);
				RenderStateSet(RS_TEXTUREADDRESS, 3);
				RenderStateSet(RS_ALPHATESTFUNCTION, 5);
			}
			RenderStateSet(RS_FOGENABLE, 0);
			RenderStateSet(RS_SRCBLEND, 5);
			RenderStateSet(RS_DESTBLEND, 6);
			RenderStateSet(RS_TEXTUREFILTER, 2);
			RenderStateSet(RS_SHADEMODE, 1);
			RenderStateSet(RS_VERTEXALPHAENABLE, 1);
			if (!maskCount) RenderStateSet(RS_TEXTUREADDRESS, 2);
			RenderStateSet(RS_TEXTUREPERSPECTIVE, 0);
			// CLEO+'s corners, turned about the middle
			float cx = (s.ax + s.bx) * 0.5f, cy = (s.ay + s.by) * 0.5f, dx = cx - s.ax, dy = cy - s.ay;
			float c = cosf(s.angle), n = sinf(s.angle);
			float v[8] = { -c * dx + n * dy + cx, -n * dx - c * dy + cy, n * dy + c * dx + cx, n * dx - c * dy + cy,
						   -c * dx - n * dy + cx, c * dy - n * dx + cy, c * dx - n * dy + cx, n * dx + c * dy + cy };
			if (maskCount > 0)
			{
				*nearScreenZ += s.depth;
				SetVerticesN(4, v, uv, s.rgba);
				*nearScreenZ -= s.depth;
				RenderStateSet(RS_TEXTURERASTER, intptr_t(s.raster));
				Im2DRenderPrimitive(PRIM_TRISTRIP, spriteVertices, 4);
			}
			else
			{
				SetVertices8(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], s.rgba, s.rgba, s.rgba, s.rgba);
				RenderStateSet(RS_TEXTURERASTER, intptr_t(s.raster));
				Im2DRenderPrimitive(PRIM_TRIFAN, spriteVertices, 4);
			}
		}
		list.clear();
	}

	// CFont::Details, as the fork's ui.cpp has it
	#pragma pack(push, 1)
	struct FontDetails
	{
		uint32_t color;
		float scaleX, scaleY, slant, slantX, slantY;
		bool left, centre, right, background, backgroundOnlyText, prop, unk, flash;
		float alpha;
		uint32_t backgroundColor;
		float wrapx, centreSize, rightJustifyWrap;
		uint8_t style, styleUnk, dropShadow;
		uint32_t dropColor;
		uint8_t edge1, edge2, pad[3];
	};
	#pragma pack(pop)
	static_assert(sizeof(FontDetails) == 0x40);
	static FontDetails *fontDetails;
	static void (*SetFontStyle)(uint8_t);
	static void (*SetJustify)(uint8_t);
	static void (*SetEdge)(int8_t);
	static void (*SetDropShadowPosition)(int8_t);
	static void (*PrintString)(float, float, uint16_t *);
	static void (*AsciiToGxtChar)(const char *, uint16_t *);
	static void DrawPrints(std::vector<Print> &list)
	{
		float mw = ScreenW() * 0.0015625f, mh = ScreenH() * 0.002232143f;
		for (Print &p : list)
		{
			FontDetails saved = *fontDetails;
			float w = p.w, h = p.h;
			if (p.fixAR) FixAspectRatio(w, h);
			SetFontStyle(p.style);
			fontDetails->scaleX = w * mw;
			fontDetails->scaleY = h * mh;
			fontDetails->prop = p.prop;
			SetJustify(p.justify);
			fontDetails->left = p.align == 1;		// eFontAlignment: centre 0, left 1, right 2
			fontDetails->centre = p.align == 0;
			fontDetails->right = p.align == 2;
			if (p.outline || p.shadow)
			{
				if (p.outline) SetEdge(int8_t(p.outline));
				else SetDropShadowPosition(int8_t(p.shadow));
				fontDetails->dropColor = p.dropColor;
			}
			else
			{
				SetEdge(0);
				SetDropShadowPosition(0);
			}
			fontDetails->background = p.background;
			fontDetails->backgroundOnlyText = false;
			if (p.background) fontDetails->backgroundColor = p.backColor;
			fontDetails->color = p.color;
			fontDetails->flash = false;
			if (p.align == 1) fontDetails->wrapx = p.wrap * mw;
			else if (p.align == 0) fontDetails->centreSize = p.wrap * mw;
			else if (p.align == 2) fontDetails->rightJustifyWrap = p.wrap * mw;
			PrintString(p.x * mw, p.y * mh, p.text.data());
			*fontDetails = saved;
		}
		list.clear();
	}
	static void Draw(int e)
	{
		DrawSprites(sprites[e]);
		DrawPrints(prints[e]);
	}
	void DrawAfterFade() { Draw(kAfterFade); }
	void ClearDrawings()	// what a draw point missed this frame, as CLEO+ before the game's process
	{
		for (int e = 0; e < kDrawEvents; e++)
		{
			sprites[e].clear();
			prints[e].clear();
		}
	}

	OpcodeResult DRAW_TEXTURE_PLUS(Thread t)
	{
		uint8_t *texture = GetPtr<uint8_t>(t);
		int e = GetInt(t);
		float x = GetFloat(t), y = GetFloat(t), w = GetFloat(t), h = GetFloat(t), angle = GetFloat(t), depth = GetFloat(t);
		bool fixAR = GetInt(t) != 0;
		int maskCount = GetInt(t);
		float *mask = GetPtr<float>(t);
		int r = GetInt(t), g = GetInt(t), b = GetInt(t), a = GetInt(t);
		if (e < 0 || e >= kDrawEvents) return OR_CONTINUE;
		if (fixAR) FixAspectRatio(w, h);
		float mw = ScreenW() * 0.0015625f, mh = ScreenH() * 0.002232143f;
		Sprite s = { texture ? At<void *>(texture, 0) : NULL,	// RwTexture's raster
					 (x - w * 0.5f) * mw, (y - h * 0.5f) * mh, (x + w * 0.5f) * mw, (y + h * 0.5f) * mh, 0, depth, Rgba(r, g, b, a), {} };
		if (maskCount > 0 && mask)
			for (int i = 0; i < std::min(maskCount, 128); i++)
			{
				s.mask.push_back(mask[i * 2] * mw);
				s.mask.push_back(mask[i * 2 + 1] * mh);
			}
		if (maskCount <= 0)
		{
			angle += 180.0f;
			while (angle > 360.0f) angle -= 360.0f;
		}
		s.angle = angle * 0.017453292f;
		sprites[e].push_back(std::move(s));
		return OR_CONTINUE;
	}
	static Print ReadPrint(Thread t, int &e, bool ext)
	{
		char buf[128];
		std::string text = ReadStringPointer(t, buf, sizeof(buf));
		Print p = {};
		p.text.resize(text.size() + 1);
		AsciiToGxtChar(text.c_str(), p.text.data());
		e = GetInt(t);
		p.x = GetFloat(t);
		p.y = GetFloat(t);
		p.w = GetFloat(t);
		p.h = GetFloat(t);
		p.fixAR = GetInt(t) != 0;
		p.style = uint8_t(GetInt(t));
		if (!ext)
		{
			p.prop = true;
			p.align = 1;
			p.wrap = 640.0f;
			p.color = Rgba(255, 255, 255, 255);
			p.outline = 1;
			p.dropColor = Rgba(0, 0, 0, 255);
			return p;
		}
		p.prop = GetInt(t) != 0;
		p.align = uint8_t(GetInt(t));
		p.wrap = GetFloat(t);
		p.justify = GetInt(t) != 0;
		int r = GetInt(t), g = GetInt(t), b = GetInt(t), a = GetInt(t);
		p.color = Rgba(r, g, b, a);
		p.outline = uint8_t(GetInt(t));
		p.shadow = uint8_t(GetInt(t));
		r = GetInt(t), g = GetInt(t), b = GetInt(t), a = GetInt(t);
		p.dropColor = Rgba(r, g, b, a);
		p.background = GetInt(t) != 0;
		r = GetInt(t), g = GetInt(t), b = GetInt(t), a = GetInt(t);
		p.backColor = Rgba(r, g, b, a);
		return p;
	}
	OpcodeResult DRAW_STRING(Thread t)
	{
		int e;
		Print p = ReadPrint(t, e, false);
		if (e >= 0 && e < kDrawEvents) prints[e].push_back(std::move(p));
		return OR_CONTINUE;
	}
	OpcodeResult DRAW_STRING_EXT(Thread t)
	{
		int e;
		Print p = ReadPrint(t, e, true);
		if (e >= 0 && e < kDrawEvents) prints[e].push_back(std::move(p));
		return OR_CONTINUE;
	}

	// -- the draw points: Render2dStuff (0, 1), CHud::Draw (2, 3), CHud::DrawRadar (4, 5),
	// CRadar::DrawRadarGangOverlay (6, 7), CRadar::DrawBlips (8, 9); AfterFade is events.cpp's
	static void (*Render2dStuff_)();
	static void Render2dStuff() { Draw(0); Render2dStuff_(); Draw(1); }
	static void (*HudDraw_)();
	static void HudDraw() { Draw(2); HudDraw_(); Draw(3); }
	static void (*DrawRadar_)();
	static void DrawRadar() { Draw(4); DrawRadar_(); Draw(5); }
	static void (*GangOverlay_)(bool);
	static void GangOverlay(bool b) { Draw(6); GangOverlay_(b); Draw(7); }

	// -- CLEO blips, drawn after the game's own
	struct Blip
	{
		void *texture;		// a CSprite2d is just its texture
		int sprite;			// the game's radar sprite, or -1 for a texture
		float x, y;
		bool shortDistance;
		uint32_t rgba;
	};
	static std::list<Blip> blips;
	static uint8_t *radarSprites, *mobileMenu;
	static void (*ToRadarSpace)(float *, const float *), (*ToScreenSpace)(float *, const float *);
	static float (*LimitRadarPoint)(float *);
	static bool (*DisplayThisBlip)(int, int8_t);
	static void (*AddBlipToLegend)(uint8_t, int);
	static void (*DrawRotatingSprite)(void *, float, float, float, float, const uint32_t *);	// CRGBA goes by address
	static int (*ZoneLockedOrUnlocked)(float, float);
	static uint8_t *scriptSprites;	// CTheScripts::ScriptSprites, 038F's textures
	const int kPropertyGreen = 33, kSpriteNone = 0;
	static void (*DrawBlips_)(float);
	static void DrawBlips(float f)
	{
		Draw(8);
		DrawBlips_(f);
		bool map = At<uint8_t>(mobileMenu, 0x8c) == 1;	// the pause menu's map, as CRadar::DrawRadarSprite tells
		for (Blip &b : blips)
		{
			float world[2] = { b.x, b.y }, radar[2], screen[2];
			ToRadarSpace(radar, world);
			float distance = LimitRadarPoint(radar);
			if (b.shortDistance && distance > 1.0f && !map) continue;
			if (map && !ZoneLockedOrUnlocked(b.x, b.y)) continue;	// CLEO+ also shows all once the map is revealed
			ToScreenSpace(screen, radar);
			if (!DisplayThisBlip(b.sprite != -1 ? b.sprite : kPropertyGreen, -99)) continue;
			void *texture = b.sprite != -1 ? At<void *>(radarSprites, b.sprite * 8) : b.texture;
			if (texture) DrawRotatingSprite(&texture, screen[0], screen[1], 0.0f, 1.0f, &b.rgba);
			if (b.sprite != -1 && b.sprite != kSpriteNone) AddBlipToLegend(0, b.sprite);
		}
		Draw(9);
	}
	OpcodeResult ADD_CLEO_BLIP(Thread t)
	{
		int id = GetInt(t);
		Blip b = {};
		b.sprite = -1;
		if (id < 0 && id > -10000) b.texture = -id <= 128 ? At<void *>(scriptSprites, (-id - 1) * 8) : NULL;	// a 038F texture
		else if (uint32_t(id) > 0x10000) b.texture = FromHandle(uint32_t(id));	// a texture's handle
		else b.sprite = id;
		b.x = GetFloat(t);
		b.y = GetFloat(t);
		b.shortDistance = GetInt(t) != 0;
		int r = GetInt(t), g = GetInt(t), bl = GetInt(t), a = GetInt(t);
		b.rgba = Rgba(r, g, bl, a);
		blips.push_back(b);
		SetInt(t, ToHandle(&blips.back()));
		return OR_CONTINUE;
	}
	OpcodeResult REMOVE_CLEO_BLIP(Thread t)
	{
		uint32_t handle = uint32_t(GetInt(t));
		void *blip = FromHandle(handle);
		for (auto it = blips.begin(); it != blips.end(); ++it)
			if (&*it == blip)
			{
				blips.erase(it);
				ForgetHandle(handle);
				break;
			}
		return OR_CONTINUE;
	}

	// -- special models: a .dff with its .txd, loaded by name
	struct SpecialModel
	{
		void *clump, *atomic;
		int txd, refs;
	};
	static int (*FindTxdSlot)(const char *);
	static int (*AddTxdSlot)(const char *, const char *, bool);
	static bool (*LoadTxd)(int, const char *);
	static void (*TxdAddRef)(int), (*TxdRemoveRef)(int), (*SetCurrentTxd)(int, const char *), (*PushCurrentTxd)(),
		(*PopCurrentTxd)();
	static void *(*StreamOpen)(int, int, const void *);
	static bool (*StreamFindChunk)(void *, unsigned, unsigned *, unsigned *);
	static void *(*ClumpStreamRead)(void *);
	static void (*StreamClose)(void *, void *);
	static void *(*GetFirstAtomic)(void *);
	static void (*ClumpDestroy)(void *);
	static void Release(SpecialModel *m)
	{
		if (--m->refs > 0) return;
		ClumpDestroy(m->clump);		// its atomic with it (CLEO+ also destroys the atomic first)
		TxdRemoveRef(m->txd);
		delete m;
	}
	OpcodeResult LOAD_SPECIAL_MODEL(Thread t)
	{
		char buf[128];
		std::string dff = std::string(ReadStringPointer(t, buf, sizeof(buf))) + ".dff";
		std::string txd = std::string(ReadStringPointer(t, buf, sizeof(buf))) + ".txd";
		SpecialModel *m = NULL;
		int slot = FindTxdSlot(txd.c_str());
		if (slot == -1) slot = AddTxdSlot(txd.c_str(), "txd", false);	// the store name the game gives
		if (slot != -1 && LoadTxd(slot, txd.c_str()))
		{
			TxdAddRef(slot);
			PushCurrentTxd();
			SetCurrentTxd(slot, NULL);
			if (void *stream = StreamOpen(2, 1, dff.c_str()))	// a file, to read
			{
				if (StreamFindChunk(stream, 0x10, NULL, NULL))		// a clump
					if (void *clump = ClumpStreamRead(stream))
					{
						if (void *atomic = GetFirstAtomic(clump)) m = new SpecialModel{ clump, atomic, slot, 1 };
						else ClumpDestroy(clump);
					}
				StreamClose(stream, NULL);
			}
			PopCurrentTxd();
			if (!m) TxdRemoveRef(slot);
		}
		SetInt(t, ToHandle(m));
		SetCondition(t, m != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult REMOVE_SPECIAL_MODEL(Thread t)
	{
		uint32_t handle = uint32_t(GetInt(t));
		if (SpecialModel *m = cast<SpecialModel *>(FromHandle(handle)))
		{
			if (m->refs == 1) ForgetHandle(handle);
			Release(m);
		}
		return OR_CONTINUE;
	}
	OpcodeResult GET_SPECIAL_MODEL_DATA(Thread t)
	{
		SpecialModel *m = GetPtr<SpecialModel>(t);
		SetInt(t, m ? ToHandle(m->clump) : 0);
		SetInt(t, m ? ToHandle(m->atomic) : 0);
		SetInt(t, m ? m->txd : -1);
		return OR_CONTINUE;
	}

	// -- render objects: a model drawn each frame on a ped's bone or on an object
	struct RenderObject
	{
		void *owner;
		void *clump, *frame, *atomic;
		SpecialModel *special;
		int model, bone;
		V3 offset, rot, scale;
		float dist[4];
		bool visible, hideIfDead, hideIfWeapon, hideIfCar;
	};
	static std::unordered_map<void *, std::list<RenderObject>> renderObjects;	// by owner
	const int kRwObject = 0x40, kFrameModelling = 0x20, kObjectParent = 0x8, kAtomicRenderCallBack = 0x70, kObjectHealth = 0x1b8;
	static void *(*FrameCreate)();
	static void *(*AtomicClone)(void *);
	static void (*AtomicSetFrame)(void *, void *);
	static void (*AtomicDestroy)(void *), (*FrameDestroy)(void *);
	static void *(*ClumpCreateInstance)(void *);
	static void (*ModelAddRef)(void *), (*ModelRemoveRef)(void *);
	static void (*FrameRotate)(void *, const V3 *, float, int);
	static void (*FrameScale)(void *, const V3 *, int);
	static void (*FrameUpdateObjects)(void *);
	static void (*ClumpRender)(void *);
	static void (*TransformPoints)(V3 *, const V3 *, int, const void *);
	static void *(*GetAnimHierarchy)(void *);
	static int (*HAnimIDGetIndex)(void *, int);
	static RwMatrix *(*GetMatrixArray)(void *);

	static void Destroy(RenderObject &o)
	{
		if (o.model > 0)
			if (void *mi = ModelInfo(o.model)) ModelRemoveRef(mi);
		if (o.clump) ClumpDestroy(o.clump);
		if (o.atomic) AtomicDestroy(o.atomic);
		if (o.frame) FrameDestroy(o.frame);
		if (o.special) Release(o.special);
	}
	static void DeleteAll(void *owner)
	{
		auto it = renderObjects.find(owner);
		if (it == renderObjects.end()) return;
		for (RenderObject &o : it->second)
		{
			ForgetHandle(ToHandle(&o));
			Destroy(o);
		}
		renderObjects.erase(it);
	}
	void OnPedDelete(void *ped) { DeleteAll(ped); }
	void OnObjectDelete(void *object) { DeleteAll(object); }

	static RenderObject *Create(void *owner, int model, SpecialModel *special, int bone, V3 offset, V3 rot)
	{
		if (!owner) return NULL;
		RenderObject o = { owner, NULL, NULL, NULL, NULL, model, bone, offset, rot, { 1, 1, 1 }, {}, true, false, false, false };
		if (special)
		{
			o.special = special;
			special->refs++;
		}
		else
		{
			uint8_t *mi = cast<uint8_t *>(ModelInfo(model));
			void *rw = mi ? At<void *>(mi, kRwObject) : NULL;
			if (!rw) return NULL;
			bool atomic = At<uint8_t>(rw, 0) == 1;	// RwObject's type: rpATOMIC 1, rpCLUMP 2
			ModelAddRef(mi);
			if (atomic)
			{
				o.frame = FrameCreate();
				o.atomic = AtomicClone(rw);
				AtomicSetFrame(o.atomic, o.frame);
			}
			else o.clump = ClumpCreateInstance(mi);
		}
		auto &list = renderObjects[owner];
		list.push_back(o);
		return &list.back();
	}
	static void Render(RenderObject &o, const RwMatrix *base)
	{
		static const V3 axes[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		void *clump = o.special && o.special->clump ? o.special->clump : o.clump;
		void *frame = clump ? At<void *>(clump, kObjectParent) : o.frame;
		if (!frame) return;
		RwMatrix &m = At<RwMatrix>(frame, kFrameModelling);
		memcpy(&m, base, sizeof(RwMatrix));
		V3 p = o.offset;
		TransformPoints(&p, &p, 1, base);
		m.pos = p;
		if (o.rot.x != 0.0f || o.rot.y != 0.0f || o.rot.z != 0.0f)
		{
			FrameRotate(frame, &axes[0], o.rot.x, 1);	// pre-concatenated
			FrameRotate(frame, &axes[1], o.rot.y, 1);
			FrameRotate(frame, &axes[2], o.rot.z, 1);
		}
		if (o.scale.x != 1.0f || o.scale.y != 1.0f || o.scale.z != 1.0f) FrameScale(frame, &o.scale, 1);
		if (o.dist[0] != 0.0f) m.at.x = o.dist[0];	// as CLEO+, which notes the last two as a likely bug
		if (o.dist[1] != 0.0f) m.at.z = o.dist[1];
		if (o.dist[2] != 0.0f) m.pos.x = o.dist[2];
		if (o.dist[3] != 0.0f) m.pos.y = o.dist[3];
		FrameUpdateObjects(frame);
		if (clump) ClumpRender(clump);
		else if (o.atomic) At<void *(*)(void *)>(o.atomic, kAtomicRenderCallBack)(o.atomic);
	}
	static void (*PedRender_)(void *);
	static void PedRender(void *ped)
	{
		PedRender_(ped);
		auto it = renderObjects.find(ped);
		void *clump = At<void *>(ped, off::RwObject);
		if (it == renderObjects.end() || !clump) return;
		void *hierarchy = GetAnimHierarchy(clump);
		if (!hierarchy) return;
		for (RenderObject &o : it->second)
		{
			if (!o.visible) continue;
			if (o.hideIfCar && At<uint8_t>(ped, 0x585) & 1) continue;	// bInVehicle
			if (o.hideIfDead && At<float>(ped, off::PedHealth) <= 0.0f) continue;
			if (o.hideIfWeapon && At<int>(ped, off::Weapons + At<int8_t>(ped, off::CurrentWeapon) * off::WeaponSize) > 0) continue;
			int i = HAnimIDGetIndex(hierarchy, o.bone);
			if (i >= 0) Render(o, GetMatrixArray(hierarchy) + i);
		}
	}
	static void (*ObjectRender_)(void *);
	static void ObjectRender(void *object)
	{
		ObjectRender_(object);
		auto it = renderObjects.find(object);
		RwMatrix *m = At<RwMatrix *>(object, off::Matrix);
		if (it == renderObjects.end() || !m) return;
		for (RenderObject &o : it->second)
			if (o.visible && !(o.hideIfDead && At<float>(object, kObjectHealth) <= 0.0f)) Render(o, m);
	}

	static V3 In3(Thread t) { V3 v; v.x = GetFloat(t); v.y = GetFloat(t); v.z = GetFloat(t); return v; }
	OpcodeResult CREATE_RENDER_OBJECT_TO_CHAR_BONE(Thread t)
	{
		void *ped = Ped(t);
		int model = GetInt(t), bone = GetInt(t);
		V3 offset = In3(t), rot = In3(t);
		SetInt(t, ToHandle(Create(ped, model, NULL, bone, offset, rot)));
		return OR_CONTINUE;
	}
	OpcodeResult CREATE_RENDER_OBJECT_TO_CHAR_BONE_FROM_SPECIAL(Thread t)
	{
		void *ped = Ped(t);
		SpecialModel *m = GetPtr<SpecialModel>(t);
		int bone = GetInt(t);
		V3 offset = In3(t), rot = In3(t);
		SetInt(t, ToHandle(m ? Create(ped, -1, m, bone, offset, rot) : NULL));
		return OR_CONTINUE;
	}
	OpcodeResult CREATE_RENDER_OBJECT_TO_OBJECT(Thread t)
	{
		void *object = Object(t);
		int model = GetInt(t);
		V3 offset = In3(t), rot = In3(t);
		SetInt(t, ToHandle(Create(object, model, NULL, -1, offset, rot)));
		return OR_CONTINUE;
	}
	OpcodeResult CREATE_RENDER_OBJECT_TO_OBJECT_FROM_SPECIAL(Thread t)
	{
		void *object = Object(t);
		SpecialModel *m = GetPtr<SpecialModel>(t);
		V3 offset = In3(t), rot = In3(t);
		SetInt(t, ToHandle(m ? Create(object, -1, m, -1, offset, rot) : NULL));
		return OR_CONTINUE;
	}
	static RenderObject *Find(uint32_t handle)
	{
		void *p = FromHandle(handle);
		for (auto &owner : renderObjects)
			for (RenderObject &o : owner.second)
				if (&o == p) return &o;
		return NULL;	// gone with its ped or object
	}
	OpcodeResult DELETE_RENDER_OBJECT(Thread t)
	{
		uint32_t handle = uint32_t(GetInt(t));
		RenderObject *o = Find(handle);
		if (!o) return OR_CONTINUE;
		auto &list = renderObjects[o->owner];
		for (auto it = list.begin(); it != list.end(); ++it)
			if (&*it == o)
			{
				Destroy(*it);
				list.erase(it);
				break;
			}
		ForgetHandle(handle);
		return OR_CONTINUE;
	}
	OpcodeResult SET_RENDER_OBJECT_AUTO_HIDE(Thread t)
	{
		RenderObject *o = Find(uint32_t(GetInt(t)));
		bool dead = GetInt(t) != 0, weapon = GetInt(t) != 0, car = GetInt(t) != 0;	// CLEO+ leaves them unread without one
		if (o) { o->hideIfDead = dead; o->hideIfWeapon = weapon; o->hideIfCar = car; }
		return OR_CONTINUE;
	}
	OpcodeResult SET_RENDER_OBJECT_VISIBLE(Thread t)
	{
		RenderObject *o = Find(uint32_t(GetInt(t)));
		bool visible = GetInt(t) != 0;
		if (o) o->visible = visible;
		return OR_CONTINUE;
	}
	OpcodeResult SET_RENDER_OBJECT_POSITION(Thread t) { RenderObject *o = Find(uint32_t(GetInt(t))); V3 v = In3(t); if (o) o->offset = v; return OR_CONTINUE; }
	OpcodeResult SET_RENDER_OBJECT_ROTATION(Thread t) { RenderObject *o = Find(uint32_t(GetInt(t))); V3 v = In3(t); if (o) o->rot = v; return OR_CONTINUE; }
	OpcodeResult SET_RENDER_OBJECT_SCALE(Thread t) { RenderObject *o = Find(uint32_t(GetInt(t))); V3 v = In3(t); if (o) o->scale = v; return OR_CONTINUE; }
	OpcodeResult SET_RENDER_OBJECT_DISTORTION(Thread t)
	{
		RenderObject *o = Find(uint32_t(GetInt(t)));
		float d[4] = { GetFloat(t), GetFloat(t), GetFloat(t), GetFloat(t) };
		if (o) memcpy(o->dist, d, sizeof(d));
		return OR_CONTINUE;
	}

	void ResetDrawing()
	{
		ClearDrawings();
		blips.clear();
	}

	bool RegisterDrawing()
	{
		bool ok =
			Sym(rsGlobal, "RsGlobal") && Sym(RenderStateSet, "_Z16RwRenderStateSet13RwRenderStatePv") &&
			Sym(Im2DRenderPrimitive, "_Z21RwIm2DRenderPrimitive15RwPrimitiveTypeP14RwOpenGLVertexi") &&
			Sym(SetVertices8, "_ZN9CSprite2d11SetVerticesEffffffffRK5CRGBAS2_S2_S2_") &&
			Sym(SetVerticesN, "_ZN9CSprite2d11SetVerticesEiPfS0_RK5CRGBA") && Sym(spriteVertices, "_ZN9CSprite2d10maVerticesE") &&
			Sym(nearScreenZ, "_ZN9CSprite2d11NearScreenZE") && Sym(recipNearClip, "_ZN9CSprite2d13RecipNearClipE") &&
			Sym(fontDetails, "_ZN5CFont7DetailsE") && Sym(SetFontStyle, "_ZN5CFont12SetFontStyleEh") &&
			Sym(SetJustify, "_ZN5CFont10SetJustifyEh") && Sym(SetEdge, "_ZN5CFont7SetEdgeEa") &&
			Sym(SetDropShadowPosition, "_ZN5CFont21SetDropShadowPositionEa") && Sym(PrintString, "_ZN5CFont11PrintStringEffPs") &&
			Sym(AsciiToGxtChar, "_Z14AsciiToGxtCharPKcPs") && Sym(radarSprites, "_ZN6CRadar16RadarBlipSpritesE") &&
			Sym(mobileMenu, "gMobileMenu") &&
			Sym(ToRadarSpace, "_ZN6CRadar35TransformRealWorldPointToRadarSpaceER9CVector2DRKS0_") &&
			Sym(ToScreenSpace, "_ZN6CRadar32TransformRadarPointToScreenSpaceER9CVector2DRKS0_") &&
			Sym(LimitRadarPoint, "_ZN6CRadar15LimitRadarPointER9CVector2D") && Sym(DisplayThisBlip, "_ZN6CRadar15DisplayThisBlipEia") &&
			Sym(AddBlipToLegend, "_ZN6CRadar19AddBlipToLegendListEhi") &&
			Sym(DrawRotatingSprite, "_ZN6CRadar23DrawRotatingRadarSpriteEP9CSprite2dffff5CRGBA") &&
			Sym(ZoneLockedOrUnlocked, "_ZN9CTheZones30GetCurrentZoneLockedOrUnlockedEff") &&
			Sym(scriptSprites, "_ZN11CTheScripts13ScriptSpritesE") && Sym(FindTxdSlot, "_ZN9CTxdStore11FindTxdSlotEPKc") && Sym(AddTxdSlot, "_ZN9CTxdStore10AddTxdSlotEPKcS1_b") &&
			 Sym(LoadTxd, "_ZN9CTxdStore7LoadTxdEiPKc") && Sym(TxdAddRef, "_ZN9CTxdStore6AddRefEi") &&
			 Sym(TxdRemoveRef, "_ZN9CTxdStore9RemoveRefEi") && Sym(SetCurrentTxd, "_ZN9CTxdStore13SetCurrentTxdEiPKc") &&
			 Sym(PushCurrentTxd, "_ZN9CTxdStore14PushCurrentTxdEv") && Sym(PopCurrentTxd, "_ZN9CTxdStore13PopCurrentTxdEv") &&
			 Sym(StreamOpen, "_Z12RwStreamOpen12RwStreamType18RwStreamAccessTypePKv") &&
			 Sym(StreamFindChunk, "_Z17RwStreamFindChunkP8RwStreamjPjS1_") && Sym(ClumpStreamRead, "_Z17RpClumpStreamReadP8RwStream") &&
			 Sym(StreamClose, "_Z13RwStreamCloseP8RwStreamPv") && Sym(GetFirstAtomic, "_Z14GetFirstAtomicP7RpClump") &&
			 Sym(ClumpDestroy, "_Z14RpClumpDestroyP7RpClump") && Sym(FrameCreate, "_Z13RwFrameCreatev") &&
			 Sym(AtomicClone, "_Z13RpAtomicCloneP8RpAtomic") && Sym(AtomicSetFrame, "_Z16RpAtomicSetFrameP8RpAtomicP7RwFrame") &&
			 Sym(AtomicDestroy, "_Z15RpAtomicDestroyP8RpAtomic") && Sym(FrameDestroy, "_Z14RwFrameDestroyP7RwFrame") &&
			 Sym(ClumpCreateInstance, "_ZN15CClumpModelInfo14CreateInstanceEv") && Sym(ModelAddRef, "_ZN14CBaseModelInfo6AddRefEv") &&
			 Sym(ModelRemoveRef, "_ZN14CBaseModelInfo9RemoveRefEv") &&
			 Sym(FrameRotate, "_Z13RwFrameRotateP7RwFramePK5RwV3df15RwOpCombineType") &&
			 Sym(FrameScale, "_Z12RwFrameScaleP7RwFramePK5RwV3d15RwOpCombineType") &&
			 Sym(FrameUpdateObjects, "_Z20RwFrameUpdateObjectsP7RwFrame") && Sym(ClumpRender, "_Z13RpClumpRenderP7RpClump") &&
			 Sym(TransformPoints, "_Z20RwV3dTransformPointsP5RwV3dPKS_iPK11RwMatrixTag") &&
			 Sym(GetAnimHierarchy, "_Z29GetAnimHierarchyFromSkinClumpP7RpClump") &&
			 Sym(HAnimIDGetIndex, "_Z17RpHAnimIDGetIndexP16RpHAnimHierarchyi") &&
			 Sym(GetMatrixArray, "_Z30RpHAnimHierarchyGetMatrixArrayP16RpHAnimHierarchy") &&
			 Hook("_Z13Render2dStuffv", cast<void *>(Render2dStuff), &Render2dStuff_) &&
			 Hook("_ZN4CHud4DrawEv", cast<void *>(HudDraw), &HudDraw_) &&
			 Hook("_ZN4CHud9DrawRadarEv", cast<void *>(DrawRadar), &DrawRadar_) &&
			 Hook("_ZN6CRadar20DrawRadarGangOverlayEb", cast<void *>(GangOverlay), &GangOverlay_) &&
			 Hook("_ZN6CRadar9DrawBlipsEf", cast<void *>(DrawBlips), &DrawBlips_) &&
			 Hook("_ZN4CPed6RenderEv", cast<void *>(PedRender), &PedRender_) &&
			 Hook("_ZN7CObject6RenderEv", cast<void *>(ObjectRender), &ObjectRender_);
		if (!ok) return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E1E, DRAW_TEXTURE_PLUS }, { 0x0E62, DRAW_STRING }, { 0x0E63, DRAW_STRING_EXT }, { 0x0E2A, ADD_CLEO_BLIP },
			{ 0x0E2B, REMOVE_CLEO_BLIP }, { 0x0F00, LOAD_SPECIAL_MODEL }, { 0x0F01, REMOVE_SPECIAL_MODEL },
			{ 0x0F05, GET_SPECIAL_MODEL_DATA }, { 0x0E2E, CREATE_RENDER_OBJECT_TO_CHAR_BONE },
			{ 0x0F02, CREATE_RENDER_OBJECT_TO_CHAR_BONE_FROM_SPECIAL }, { 0x0F03, CREATE_RENDER_OBJECT_TO_OBJECT },
			{ 0x0F04, CREATE_RENDER_OBJECT_TO_OBJECT_FROM_SPECIAL }, { 0x0E2F, DELETE_RENDER_OBJECT },
			{ 0x0E30, SET_RENDER_OBJECT_AUTO_HIDE }, { 0x0E31, SET_RENDER_OBJECT_VISIBLE }, { 0x0E35, SET_RENDER_OBJECT_POSITION },
			{ 0x0E36, SET_RENDER_OBJECT_ROTATION }, { 0x0E37, SET_RENDER_OBJECT_SCALE }, { 0x0E3A, SET_RENDER_OBJECT_DISTORTION } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}
