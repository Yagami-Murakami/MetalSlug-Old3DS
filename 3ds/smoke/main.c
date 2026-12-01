#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <string.h>

extern const unsigned char _binary_smoke_shbin_start[];
extern const unsigned char _binary_smoke_shbin_end[];

#define DISPLAY_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

typedef struct {
	float x;
	float y;
	float z;
} vertex_t;

static const vertex_t g_triangle[] = {
	{ 200.0f, 200.0f, 0.5f },
	{ 100.0f, 40.0f, 0.5f },
	{ 300.0f, 40.0f, 0.5f },
};

static DVLB_s *g_shader_dvlb;
static shaderProgram_s g_shader_program;
static bool g_program_initialized;
static C3D_Mtx g_projection;
static int g_projection_location;
static void *g_vertex_buffer;
static C3D_RenderTarget *g_top_target;

static bool scene_init(void)
{
	g_top_target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	if (!g_top_target)
		return false;
	C3D_RenderTargetSetOutput(g_top_target, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

	const u32 shader_size = (u32)(_binary_smoke_shbin_end - _binary_smoke_shbin_start);
	g_shader_dvlb = DVLB_ParseFile((u32 *)_binary_smoke_shbin_start, shader_size);
	if (!g_shader_dvlb)
		return false;
	if (R_FAILED(shaderProgramInit(&g_shader_program)))
		return false;
	g_program_initialized = true;
	shaderProgramSetVsh(&g_shader_program, &g_shader_dvlb->DVLE[0]);
	C3D_BindProgram(&g_shader_program);
	g_projection_location = shaderInstanceGetUniformLocation(g_shader_program.vertexShader, "projection");

	C3D_AttrInfo *attributes = C3D_GetAttrInfo();
	AttrInfo_Init(attributes);
	AttrInfo_AddLoader(attributes, 0, GPU_FLOAT, 3);
	AttrInfo_AddFixed(attributes, 1);
	C3D_FixedAttribSet(1, 1.0f, 0.43f, 0.08f, 1.0f);

	Mtx_OrthoTilt(&g_projection, 0.0f, 400.0f, 0.0f, 240.0f, 0.0f, 1.0f, true);
	g_vertex_buffer = linearAlloc(sizeof(g_triangle));
	if (!g_vertex_buffer)
		return false;
	memcpy(g_vertex_buffer, g_triangle, sizeof(g_triangle));

	C3D_BufInfo *buffer_info = C3D_GetBufInfo();
	BufInfo_Init(buffer_info);
	BufInfo_Add(buffer_info, g_vertex_buffer, sizeof(vertex_t), 1, 0x0);

	C3D_TexEnv *texture_env = C3D_GetTexEnv(0);
	C3D_TexEnvInit(texture_env);
	C3D_TexEnvSrc(texture_env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
	C3D_TexEnvFunc(texture_env, C3D_Both, GPU_REPLACE);
	return true;
}

static void scene_render(void)
{
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_projection_location, &g_projection);
	C3D_DrawArrays(GPU_TRIANGLES, 0, sizeof(g_triangle) / sizeof(g_triangle[0]));
}

static void scene_exit(void)
{
	if (g_vertex_buffer)
		linearFree(g_vertex_buffer);
	if (g_program_initialized)
		shaderProgramFree(&g_shader_program);
	if (g_shader_dvlb)
		DVLB_Free(g_shader_dvlb);
	if (g_top_target)
		C3D_RenderTargetDelete(g_top_target);
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_BOTTOM, NULL);
	if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
		printf("ERRO: C3D_Init falhou\n");
		gfxExit();
		return 1;
	}

	if (!scene_init()) {
		printf("ERRO: inicializacao do PICA200 falhou\n");
		scene_exit();
		C3D_Fini();
		gfxExit();
		return 1;
	}

	printf("Metal Slug Native - smoke 3DS\n");
	printf("\nPICA200: triangulo laranja no topo\n");
	printf("Citro3D/libctru inicializados\n");
	printf("\nHID: pressione botoes\n");
	printf("START encerra o app\n\n");
	unsigned int frame_count = 0;
	while (aptMainLoop()) {
		hidScanInput();
		const u32 keys_down = hidKeysDown();
		const u32 keys_held = hidKeysHeld();
		if (keys_down & KEY_START)
			break;
		printf("\x1b[10;1HFrame: %08u\x1b[K", frame_count++);
		printf("\x1b[12;1HHID held: 0x%08lX\x1b[K", (unsigned long)keys_held);
		printf("\x1b[13;1HHID down: 0x%08lX\x1b[K", (unsigned long)keys_down);

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C3D_RenderTargetClear(g_top_target, C3D_CLEAR_ALL, 0x102038FF, 0);
		C3D_FrameDrawOn(g_top_target);
		scene_render();
		C3D_FrameEnd(0);
	}

	scene_exit();
	C3D_Fini();
	gfxExit();
	return 0;
}
