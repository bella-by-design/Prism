/**
 * @file class1/deferred/shadowUtil.glsl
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

uniform sampler2D   normalMap;

#if defined(SUN_SHADOW)
uniform sampler2DShadow shadowMap0;
uniform sampler2DShadow shadowMap1;
uniform sampler2DShadow shadowMap2;
uniform sampler2DShadow shadowMap3;
#endif

#if defined(SPOT_SHADOW)
uniform sampler2DShadow shadowMap4;
uniform sampler2DShadow shadowMap5;
#endif

uniform vec3 sun_dir;
uniform vec3 moon_dir;
uniform vec2 shadow_res;
uniform vec2 proj_shadow_res;
uniform mat4 shadow_matrix[6];
uniform vec4 shadow_clip;
uniform float shadow_bias;
uniform float shadow_offset;
uniform float spot_shadow_bias;
uniform float spot_shadow_offset;
uniform mat4 inv_proj;
uniform vec2 screen_res;
uniform int sun_up_factor;
uniform int shadow_main_reproject;

float pcfShadow(sampler2DShadow shadowMap, vec3 norm, vec4 stc, float bias_mul, vec2 pos_screen, vec3 light_dir)
{
#if defined(SUN_SHADOW)
    float offset = shadow_bias * bias_mul;
    stc.xyz /= stc.w;
    stc.z += offset * 2.0;
    vec2 inv_res = 1.0 / shadow_res;
    stc.x = floor(stc.x*shadow_res.x + fract(pos_screen.y*shadow_res.y)) * inv_res.x; // add some chaotic jitter to X sample pos according to Y to disguise the snapping going on here
    float cs = texture(shadowMap, stc.xyz);
    float shadow = cs * 4.0;
    shadow += texture(shadowMap, stc.xyz+vec3( 1.5*inv_res.x,  0.5*inv_res.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3( 0.5*inv_res.x, -1.5*inv_res.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3(-1.5*inv_res.x, -0.5*inv_res.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3(-0.5*inv_res.x,  1.5*inv_res.y, 0.0));
    return clamp(shadow * 0.125, 0.0, 1.0);
#else
    return 1.0;
#endif
}

float pcfSpotShadow(sampler2DShadow shadowMap, vec4 stc, float bias_scale, vec2 pos_screen)
{
#if defined(SPOT_SHADOW)
    if (stc.w <= 0.0)
    {
        return 1.0;
    }
    stc.xyz /= stc.w;
    if (stc.x < 0.0 || stc.x > 1.0 || stc.y < 0.0 || stc.y > 1.0 || stc.z < 0.0 || stc.z > 1.0)
    {
        return 1.0;
    }
    stc.z += spot_shadow_bias * bias_scale;
    stc.x = floor(proj_shadow_res.x * stc.x + fract(pos_screen.y*0.666666666)) / proj_shadow_res.x; // snap

    float cs = texture(shadowMap, stc.xyz);
    float shadow = cs;

    vec2 off = 1.0/proj_shadow_res;
    off.y *= 1.5;

    shadow += texture(shadowMap, stc.xyz+vec3(off.x*2.0, off.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3(off.x, -off.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3(-off.x, off.y, 0.0));
    shadow += texture(shadowMap, stc.xyz+vec3(-off.x*2.0, -off.y, 0.0));
    return shadow*0.2;
#else
    return 1.0;
#endif
}

float sampleDirectionalShadow(vec3 pos, vec3 norm, vec2 pos_screen)
{
#if defined(SUN_SHADOW)
    float shadow = 0.0f;
    vec3 light_dir = normalize((sun_up_factor == 1) ? sun_dir : moon_dir);

    float dp_directional_light = max(0.0, dot(norm.xyz, light_dir));
          dp_directional_light = clamp(dp_directional_light, 0.0, 1.0);

    vec3 shadow_pos = pos.xyz;

    vec3 offset = light_dir.xyz * (1.0 - dp_directional_light);

    shadow_pos += offset * shadow_offset * 2.0;

    vec4 spos = vec4(shadow_pos.xyz, 1.0);

    if (shadow_main_reproject != 0)
    {
        vec2 margin = 2.5 / max(shadow_res, vec2(1.0));
        vec3 lo = vec3(margin, 0.001);
        vec3 hi = vec3(1.0 - margin, 0.999);
        vec4 lp = shadow_matrix[0] * spos;
        if (all(greaterThan(lp.xyz, lo)) && all(lessThan(lp.xyz, hi)))
        {
            return pcfShadow(shadowMap0, norm, lp, 1.0, pos_screen, light_dir);
        }
        lp = shadow_matrix[1] * spos;
        if (all(greaterThan(lp.xyz, lo)) && all(lessThan(lp.xyz, hi)))
        {
            return pcfShadow(shadowMap1, norm, lp, 1.0, pos_screen, light_dir);
        }
        lp = shadow_matrix[2] * spos;
        if (all(greaterThan(lp.xyz, lo)) && all(lessThan(lp.xyz, hi)))
        {
            return pcfShadow(shadowMap2, norm, lp, 1.0, pos_screen, light_dir);
        }
        lp = shadow_matrix[3] * spos;
        if (all(greaterThan(lp.xyz, lo)) && all(lessThan(lp.xyz, hi)))
        {
            return pcfShadow(shadowMap3, norm, lp, 1.0, pos_screen, light_dir);
        }
        return 1.0f;
    }

    if (spos.z > -shadow_clip.w)
    {
        vec4 lpos;
        vec4 near_split = shadow_clip*-0.75;
        vec4 far_split = shadow_clip*-1.25;
        vec4 transition_domain = near_split-far_split;
        float weight = 0.0;

        if (spos.z < near_split.z)
        {
            float w = 1.0 - max(spos.z-far_split.z, 0.0)/transition_domain.z;
            if (w > 0.0001)
            {
                lpos = shadow_matrix[3]*spos;
                shadow += pcfShadow(shadowMap3, norm, lpos, 1.0, pos_screen, light_dir)*w;
                weight += w;
            }
            shadow += max((pos.z+shadow_clip.z)/(shadow_clip.z-shadow_clip.w)*2.0-1.0, 0.0);
        }

        if (spos.z < near_split.y && spos.z > far_split.z)
        {
            float w = 1.0 - max(spos.z-far_split.y, 0.0)/transition_domain.y - max(near_split.z-spos.z, 0.0)/transition_domain.z;
            if (w > 0.0001)
            {
                lpos = shadow_matrix[2]*spos;
                shadow += pcfShadow(shadowMap2, norm, lpos, 1.0, pos_screen, light_dir)*w;
                weight += w;
            }
        }

        if (spos.z < near_split.x && spos.z > far_split.y)
        {
            float w = 1.0 - max(spos.z-far_split.x, 0.0)/transition_domain.x - max(near_split.y-spos.z, 0.0)/transition_domain.y;
            if (w > 0.0001)
            {
                lpos = shadow_matrix[1]*spos;
                shadow += pcfShadow(shadowMap1, norm, lpos, 1.0, pos_screen, light_dir)*w;
                weight += w;
            }
        }

        if (spos.z > far_split.x)
        {
            float w = 1.0 - max(near_split.x-spos.z, 0.0)/transition_domain.x;
            if (w > 0.0001)
            {
                lpos = shadow_matrix[0]*spos;
                shadow += pcfShadow(shadowMap0, norm, lpos, 1.0, pos_screen, light_dir)*w;
                weight += w;
            }
        }

        shadow /= weight;
    }
    else
    {
        return 1.0f; // lit beyond the far split...
    }
    //shadow = min(dp_directional_light,shadow);
    return shadow;
#else
    return 1.0;
#endif
}

float sampleSpotShadow(vec3 pos, vec3 norm, int index, vec2 pos_screen)
{
#if defined(SPOT_SHADOW)
    mat4 smat = (index == 0) ? shadow_matrix[4] : shadow_matrix[5];
    if (smat[0].w == 0.0 && smat[1].w == 0.0 && smat[2].w == 0.0 && smat[3].w == 0.0)
    {
        return 1.0f;
    }

    float shadow = 0.0f;
    pos += norm * spot_shadow_offset;

    vec4 spos = vec4(pos,1.0);
    if (spos.z > -shadow_clip.w)
    {
        vec4 lpos = smat * spos;
        if (lpos.w <= 0.0)
        {
            return 1.0f;
        }

        vec4 near_split = shadow_clip*-0.75;
        vec4 far_split = shadow_clip*-1.25;
        vec4 transition_domain = near_split-far_split;
        float w = 1.0 - max(spos.z-far_split.z, 0.0)/transition_domain.z;

        if (index == 0)
        {
            shadow += pcfSpotShadow(shadowMap4, lpos, 0.8, spos.xy)*w;
        }
        else
        {
            shadow += pcfSpotShadow(shadowMap5, lpos, 0.8, spos.xy)*w;
        }
        shadow += max((pos.z+shadow_clip.z)/(shadow_clip.z-shadow_clip.w)*2.0-1.0, 0.0);
        shadow /= w;
    }
    else
    {
        shadow = 1.0f;
    }
    return shadow;
#else
    return 1.0;
#endif
}

