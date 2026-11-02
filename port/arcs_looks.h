/* SPDX-License-Identifier: MPL-2.0 */
/* The Looks' single-pass shaders on the RG ARC-S, for port/arcs.c. From
 * Sharp-Shimmerless-Shader by zadpos (Woohyun-Kang), public domain / CC0,
 * https://github.com/Woohyun-Kang/Sharp-Shimmerless-Shader at 2a74e7a: its
 * sharp-shimmerless, -grid and -scanlines fragment programs, with their
 * default parameters, ported to this port's GLES 3 pass: u_tex, u_size and
 * u_scale for Texture, TextureSize and OutputSize/InputSize, its vertex
 * outputs worked out here from v_src, the source position in texels, and the
 * colour through panel(). */
#ifndef ARCS_LOOKS_H
#define ARCS_LOOKS_H

#define LOOK_HEAD \
	"#version 300 es\n" \
	"precision highp float;\n" \
	"uniform sampler2D u_tex;\n" \
	"uniform vec2 u_size;\n" \
	"uniform vec2 u_scale;\n" \
	PANEL_COLOR \
	"in vec2 v_src;\n" \
	"out vec4 o_color;\n"

static const char *SHIMMERLESS_SHADER =
	LOOK_HEAD
	"void main()\n"
	"{\n"
	"	vec2 pixel = v_src * u_scale;\n"
	"	vec2 scale = u_scale;\n"
	"	vec2 invscale = 1.0 / u_scale;\n"
	"	vec2 pixel_tl = floor(pixel);\n"
	"	vec2 pixel_br = ceil(pixel);\n"
	"	vec2 texel_tl = floor(invscale * pixel_tl);\n"
	"	vec2 texel_br = floor(invscale * pixel_br);\n"
	"	vec2 mod_texel = texel_br + vec2(0.5, 0.5);\n"
	"	mod_texel -= (vec2(1.0, 1.0) - step(texel_br, texel_tl)) * (scale * texel_br - pixel_tl);\n"
	"	o_color = panel(vec4(texture(u_tex, mod_texel / u_size).rgb, 1.0));\n"
	"}\n";

static const char *GRID_SHADER =
	LOOK_HEAD
	"#define GRID_RATIO_X 0.3\n"
	"#define GRID_RATIO_Y 0.3\n"
	"#define GRID_OPACITY_X 0.3\n"
	"#define GRID_OPACITY_Y 0.3\n"
	"void main()\n"
	"{\n"
	"	vec2 pixel = v_src * u_scale;\n"
	"	vec2 scale = u_scale;\n"
	"	vec2 invscale = 1.0 / u_scale;\n"
	"	vec2 pixel_tl = invscale * floor(pixel);\n"
	"	vec2 pixel_br = invscale * ceil(pixel);\n"
	"	vec2 texel_tl = floor(pixel_tl);\n"
	"	vec2 texel_br = floor(pixel_br);\n"
	"	vec2 grid_ratio = vec2(1.0 - GRID_RATIO_X, 1.0 - GRID_RATIO_Y);\n"
	"	vec2 grid_alpha = vec2(1.0 - GRID_OPACITY_X, 1.0 - GRID_OPACITY_Y);\n"
	"	vec2 area_tl = mix(\n"
	"		grid_ratio - fract(pixel_tl) + grid_alpha * (1.0 - grid_ratio),\n"
	"		grid_alpha * (1.0 - grid_ratio),\n"
	"		step(grid_ratio, fract(pixel_tl)));\n"
	"	vec2 area_br = mix(\n"
	"		fract(pixel_br),\n"
	"		grid_ratio + grid_alpha * (fract(pixel_br) - grid_ratio),\n"
	"		step(grid_ratio, fract(pixel_br)));\n"
	"	vec2 interp_ratio = area_br / (area_tl + area_br);\n"
	"	interp_ratio = mix(interp_ratio, vec2(1.0, 1.0), step(texel_br, texel_tl));\n"
	"	vec2 scanline_factor = (fract(pixel_br) + clamp(grid_ratio - fract(pixel_tl), 0.0, 1.0)) / invscale;\n"
	"	scanline_factor = mix(scanline_factor, grid_ratio / invscale, step(grid_ratio, fract(pixel_br)));\n"
	"	scanline_factor = mix(scanline_factor, clamp((grid_ratio - fract(pixel_tl)) / invscale, 0.0, 1.0), step(texel_br, texel_tl));\n"
	"	scanline_factor = grid_alpha + (1.0 - grid_alpha) * scanline_factor;\n"
	"	float factor = scanline_factor.x * scanline_factor.y;\n"
	"	vec2 mod_texel = texel_br - vec2(0.5, 0.5) + interp_ratio;\n"
	"	o_color = panel(vec4(factor * texture(u_tex, mod_texel / u_size).rgb, 1.0));\n"
	"}\n";

static const char *SCANLINES_SHADER =
	LOOK_HEAD
	"#define GRID_RATIO_X 0.0\n"
	"#define GRID_OPACITY_X 0.0\n"
	"#define GRID_RATIO_Y 0.3\n"
	"#define GRID_OPACITY_Y 0.3\n"
	"void main()\n"
	"{\n"
	"	vec2 pixel = v_src * u_scale;\n"
	"	vec2 scale = u_scale;\n"
	"	vec2 invscale = 1.0 / u_scale;\n"
	"	vec2 pixel_tl = invscale * floor(pixel);\n"
	"	vec2 pixel_br = invscale * ceil(pixel);\n"
	"	vec2 texel_tl = floor(pixel_tl);\n"
	"	vec2 texel_br = floor(pixel_br);\n"
	"	vec2 grid_ratio = vec2(1.0 - GRID_RATIO_X, 1.0 - GRID_RATIO_Y);\n"
	"	vec2 grid_alpha = vec2(1.0 - GRID_OPACITY_X, 1.0 - GRID_OPACITY_Y);\n"
	"	vec2 area_tl = mix(\n"
	"		grid_ratio - fract(pixel_tl) + grid_alpha * (1.0 - grid_ratio),\n"
	"		grid_alpha * (1.0 - grid_ratio),\n"
	"		step(grid_ratio, fract(pixel_tl)));\n"
	"	vec2 area_br = mix(\n"
	"		fract(pixel_br),\n"
	"		grid_ratio + grid_alpha * (fract(pixel_br) - grid_ratio),\n"
	"		step(grid_ratio, fract(pixel_br)));\n"
	"	vec2 interp_ratio = area_br / (area_tl + area_br);\n"
	"	interp_ratio = mix(interp_ratio, vec2(1.0, 1.0), step(texel_br, texel_tl));\n"
	"	vec2 scanline_factor = (fract(pixel_br) + clamp(grid_ratio - fract(pixel_tl), 0.0, 1.0)) / invscale;\n"
	"	scanline_factor = mix(scanline_factor, grid_ratio / invscale, step(grid_ratio, fract(pixel_br)));\n"
	"	scanline_factor = mix(scanline_factor, clamp((grid_ratio - fract(pixel_tl)) / invscale, 0.0, 1.0), step(texel_br, texel_tl));\n"
	"	scanline_factor = grid_alpha + (1.0 - grid_alpha) * scanline_factor;\n"
	"	float factor = scanline_factor.x * scanline_factor.y;\n"
	"	vec2 mod_texel = texel_br - vec2(0.5, 0.5) + interp_ratio;\n"
	"	o_color = panel(vec4(factor * texture(u_tex, mod_texel / u_size).rgb, 1.0));\n"
	"}\n";

#endif
