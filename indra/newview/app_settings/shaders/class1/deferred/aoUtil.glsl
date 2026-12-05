/**
 * @file class1/deferred/aoUtil.glsl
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

uniform sampler2D   noiseMap;
uniform sampler2D   depthMap;

uniform float ssao_radius;
uniform float ssao_max_radius;
uniform float ssao_factor;
uniform float ssao_factor_inv;

uniform mat4 inv_proj;
uniform vec2 screen_res;

vec2 getScreenCoordinateAo(vec2 screenpos)
{
    vec2 sc = screenpos.xy * 2.0;
    return sc - vec2(1.0, 1.0);
}

float getDepthAo(vec2 pos_screen)
{
    float depth = texture(depthMap, pos_screen).r;
    return depth;
}

vec3 getPositionAo(vec2 pos_screen)
{
    float ndc_z = texture(depthMap, pos_screen).r * 2.0 - 1.0;
    vec2 sc = pos_screen * 2.0 - 1.0;
    float w = inv_proj[2][3] * ndc_z + inv_proj[3][3];
    vec3 pos = vec3(
        inv_proj[0][0] * sc.x + inv_proj[2][0] * ndc_z + inv_proj[3][0],
        inv_proj[1][1] * sc.y + inv_proj[2][1] * ndc_z + inv_proj[3][1],
        inv_proj[2][2] * ndc_z + inv_proj[3][2]);
    return pos / w;
}

const vec2 AO_KERN[8] = vec2[8](
    vec2(-1.0, 0.0) * (0.125 * 0.125),
    vec2(1.0, 0.0) * (0.250 * 0.250),
    vec2(0.0, 1.0) * (0.375 * 0.375),
    vec2(0.0, -1.0) * (0.500 * 0.500),
    vec2(0.7071, 0.7071) * (0.625 * 0.625),
    vec2(-0.7071, -0.7071) * (0.750 * 0.750),
    vec2(-0.7071, 0.7071) * (0.875 * 0.875),
    vec2(0.7071, -0.7071) * (1.000 * 1.000)
);

//calculate decreases in ambient lighting when crowded out (SSAO)
float calcAmbientOcclusion(vec4 pos, vec3 norm, vec2 pos_screen)
{
    vec3 pos_world = pos.xyz;
    if (-pos_world.z > 64.0)
    {
        return 1.0;
    }
    float ret = 1.0;
    vec2 noise_reflect = texture(noiseMap, pos_screen.xy * (screen_res * (1.0 / 128.0))).xy;

    float angle_hidden = 0.0;
    float points = 0.0;

    float scale = min(ssao_radius / -pos_world.z, ssao_max_radius);
    vec2 scale_uv = scale / screen_res;

    // it was found that keeping # of samples a constant was the fastest, probably due to compiler optimizations (unrolling?)
    for (int i = 0; i < 8; i++)
    {
        vec2 samppos_screen = pos_screen + scale_uv * reflect(AO_KERN[i], noise_reflect);
        vec3 samppos_world = getPositionAo(samppos_screen);

        vec3 diff = pos_world - samppos_world;
        float dist2 = dot(diff, diff);

        float funky_val = (-dot(diff, norm) > 0.05) ? 1.0 : 0.0;
        angle_hidden += funky_val * min(1.0 / dist2, ssao_factor_inv);

        // 'blocked' samples (significantly closer to camera relative to pos_world) are "no data", not "no occlusion"
        points += (diff.z > -1.0) ? 1.0 : 0.0;
    }

    angle_hidden = min(ssao_factor*angle_hidden/points, 1.0);

    float points_val = (points > 0.0) ? 1.0 : 0.0;
    ret = (1.0 - (points_val * angle_hidden));

    ret = max(ret, 0.0);
    return min(ret, 1.0);
}

