/**
 * @file blurLightF.glsl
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

/*[EXTRA_CODE_HERE]*/

out vec4 frag_color;

uniform sampler2D lightMap;

uniform float dist_factor;
uniform float blur_size;
uniform vec2 delta;
uniform vec2 screen_res;
uniform vec3 kern[4];
uniform float kern_scale;

in vec2 vary_fragcoord;

vec4 getPosition(vec2 pos_screen);
vec4 getPositionWithDepth(vec2 pos_screen, float depth);
float getDepth(vec2 pos_screen);
vec4 getNorm(vec2 pos_screen);

void main()
{
    vec2 tc = vary_fragcoord.xy;
    vec4 ccol = texture(lightMap, tc).rgba;
    float depth = getDepth(tc);
    if (depth >= 0.99999)
    {
        frag_color = max(ccol, vec4(0));
        return;
    }
    vec3 pos = getPositionWithDepth(tc, depth).xyz;
    if (-pos.z > 64.0)
    {
        frag_color = max(ccol, vec4(0));
        return;
    }
    vec4 norm = getNorm(tc);

    vec2 dlt = kern_scale * delta / (1.0+norm.xy*norm.xy);
    dlt /= max(-pos.z*dist_factor, 1.0);

    vec2 defined_weight = kern[0].xy; // special case the first (centre) sample's weight in the blur; we have to sample it anyway so we get it for 'free'
    vec4 col = defined_weight.xyxx * ccol;

    // relax tolerance according to distance to avoid speckling artifacts, as angles and distances are a lot more abrupt within a small screen area at larger distances
    float pointplanedist_tolerance_pow2 = pos.z*pos.z*0.00005;

    // perturb sampling origin slightly in screen-space to hide edge-ghosting artifacts where smoothing radius is quite large
    tc *= screen_res;
    float tc_mod = 0.5*(tc.x + tc.y);
    tc_mod -= floor(tc_mod);
    tc_mod *= 2.0;
    tc += ( (tc_mod - 0.5) * kern[1].z * dlt * 0.5 );

    vec2 inv_screen_res = 1.0 / screen_res;
    vec2 tc_uv = tc * inv_screen_res;
    vec2 dlt_uv = dlt * (2.0 * inv_screen_res);

    for (int i = 1; i < 4; i++)
    {
        vec2 off = kern[i].z * dlt_uv;
        vec2 samptc_p = tc_uv + off;
        vec3 samppos_p = getPosition(samptc_p).xyz;
        float dp = dot(norm.xyz, samppos_p - pos);
        if (dp*dp <= pointplanedist_tolerance_pow2)
        {
            col += texture(lightMap, samptc_p)*kern[i].xyxx;
            defined_weight += kern[i].xy;
        }

        vec2 samptc_n = tc_uv - off;
        vec3 samppos_n = getPosition(samptc_n).xyz;
        float dn = dot(norm.xyz, samppos_n - pos);
        if (dn*dn <= pointplanedist_tolerance_pow2)
        {
            col += texture(lightMap, samptc_n)*kern[i].xyxx;
            defined_weight += kern[i].xy;
        }
    }

    col /= defined_weight.xyxx;
    //col.y *= col.y;

    frag_color = max(col, vec4(0));

#ifdef IS_AMD_CARD
    // If it's AMD make sure the GLSL compiler sees the arrays referenced once by static index. Otherwise it seems to optimise the storage awawy which leads to unfun crashes and artifacts.
    vec3 dummy1 = kern[0];
    vec3 dummy2 = kern[3];
#endif
}

