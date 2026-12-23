/**
 * @file materialV.glsl
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2007, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#define DIFFUSE_ALPHA_MODE_IGNORE 0
#define DIFFUSE_ALPHA_MODE_BLEND 1
#define DIFFUSE_ALPHA_MODE_MASK 2
#define DIFFUSE_ALPHA_MODE_EMISSIVE 3

uniform mat4 modelview_matrix;
uniform mat4 projection_matrix;
uniform mat4 modelview_projection_matrix;
invariant gl_Position;

#if (DIFFUSE_ALPHA_MODE == DIFFUSE_ALPHA_MODE_IGNORE || DIFFUSE_ALPHA_MODE == DIFFUSE_ALPHA_MODE_EMISSIVE)
uniform vec4 clipPlane;
uniform float mirror_flag;
#endif

#ifdef HAS_SKIN
mat4 getObjectSkinnedTransform();
#else
uniform mat3 normal_matrix;
#endif
#ifdef HAS_RIGGED_BINDLESS
flat out int vary_draw_id;
#endif

out vec3 vary_position;

uniform mat4 texture_matrix0;

in vec3 position;
in vec4 diffuse_color;
in vec3 normal;
in vec2 texcoord0;


#ifdef HAS_NORMAL_MAP
in vec4 tangent;
in vec2 texcoord1;

out vec3 vary_tangent;
flat out float vary_sign;
out vec3 vary_normal;

out vec2 vary_texcoord1;
#else
out vec3 vary_normal;
#endif

#ifdef HAS_SPECULAR_MAP
in vec2 texcoord2;
out vec2 vary_texcoord2;
#endif

out vec4 vertex_color;
out vec2 vary_texcoord0;

void main()
{
#ifdef HAS_SKIN
    mat4 mat = getObjectSkinnedTransform();

    vec3 pos = (modelview_matrix * (mat * vec4(position.xyz, 1.0))).xyz;

    vary_position = pos;

    gl_Position = projection_matrix * vec4(pos, 1.0);

#else
    //transform vertex
    gl_Position = modelview_projection_matrix * vec4(position.xyz, 1.0);

#endif
#ifdef HAS_RIGGED_BINDLESS
    vary_draw_id = gl_DrawIDARB;
#endif

    vary_texcoord0 = (texture_matrix0 * vec4(texcoord0,0,1)).xy;

#ifdef HAS_NORMAL_MAP
    vary_texcoord1 = (texture_matrix0 * vec4(texcoord1,0,1)).xy;
#endif

#ifdef HAS_SPECULAR_MAP
    vary_texcoord2 = (texture_matrix0 * vec4(texcoord2,0,1)).xy;
#endif

#ifdef HAS_SKIN
    mat3 mv3 = mat3(modelview_matrix);
    mat3 skin3 = mat3(mat);
    vec3 n = normalize(mv3 * (skin3 * normal.xyz));
#ifdef HAS_NORMAL_MAP
    vec3 t = normalize(mv3 * (skin3 * tangent.xyz));

    vary_tangent = t;
    vary_sign = tangent.w;
    vary_normal = n;
#else //HAS_NORMAL_MAP
    vary_normal  = n;
#endif //HAS_NORMAL_MAP
#else //HAS_SKIN
    vec3 n = normalize(normal_matrix * normal);
#ifdef HAS_NORMAL_MAP
    vec3 t = normalize(normal_matrix * tangent.xyz);

    vary_tangent = t;
    vary_sign = tangent.w;
    vary_normal = n;
#else //HAS_NORMAL_MAP
    vary_normal = n;
#endif //HAS_NORMAL_MAP
#endif //HAS_SKIN

    vertex_color = diffuse_color;

#if !defined(HAS_SKIN)
    vary_position = (modelview_matrix*vec4(position.xyz, 1.0)).xyz;
#endif

#if (DIFFUSE_ALPHA_MODE == DIFFUSE_ALPHA_MODE_IGNORE || DIFFUSE_ALPHA_MODE == DIFFUSE_ALPHA_MODE_EMISSIVE)
    gl_ClipDistance[0] = (mirror_flag > 0.0) ? (dot(vary_position, clipPlane.xyz) + clipPlane.w) : 1.0;
#endif
}

