/**
 * @file postDeferredF.glsl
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

uniform sampler2D diffuseRect;

uniform mat4 inv_proj;
uniform vec2 screen_res;
uniform float max_cof;
uniform float res_scale;

in vec2 vary_fragcoord;

void dofSample(inout vec4 diff, inout float w, float min_sc, vec2 tc)
{
    vec4 s = texture(diffuseRect, tc);

    float sc = abs(s.a*2.0-1.0)*max_cof;

    if (sc > min_sc) //sampled pixel is more "out of focus" than current sample radius
    {
        float wg = 0.25;

        // de-weight dull areas to make highlights 'pop'
        wg += s.r+s.g+s.b;

        diff += wg*s;

        w += wg;
    }
}

void dofSampleNear(inout vec4 diff, inout float w, float min_sc, vec2 tc)
{
    vec4 s = texture(diffuseRect, tc);

    float wg = 0.25;

    // de-weight dull areas to make highlights 'pop'
    wg += s.r+s.g+s.b;

    diff += wg*s;

    w += wg;
}

vec3 clampHDRRange(vec3 color);

void main()
{
    vec2 tc = vary_fragcoord.xy;

    vec4 diff = texture(diffuseRect, vary_fragcoord.xy);

    {
        float w = 1.0;

        float sc = (diff.a*2.0-1.0)*max_cof;

        if (abs(sc) > 0.5)
        {
            const float TWO_PI = 6.28318530717958647692528;
            vec2 inv_screen_res = 1.0 / screen_res;

            // sample quite uniformly spaced points within a circle, for a circular 'bokeh'
            if (sc > 0.5)
            {
                while (sc > 0.5)
                {
                    int its = int(max(1.0,(sc*3.7)));
                    float step_ang = TWO_PI / float(its);
                    float ca = cos(step_ang);
                    float sa = sin(step_ang);
                    float sx = sc * sin(sc);
                    float cy = sc * cos(sc);
                    for (int i=0; i<its; ++i)
                    {
                        dofSampleNear(diff, w, sc, vary_fragcoord.xy + vec2(sx, cy) * inv_screen_res);
                        float nx = sx * ca + cy * sa;
                        cy = cy * ca - sx * sa;
                        sx = nx;
                    }
                    sc -= 1.0;
                }
            }
            else
            {
                sc = abs(sc);
                while (sc > 0.5)
                {
                    int its = int(max(1.0,(sc*3.7)));
                    float step_ang = TWO_PI / float(its);
                    float ca = cos(step_ang);
                    float sa = sin(step_ang);
                    float sx = sc * sin(sc);
                    float cy = sc * cos(sc);
                    for (int i=0; i<its; ++i)
                    {
                        dofSample(diff, w, sc, vary_fragcoord.xy + vec2(sx, cy) * inv_screen_res);
                        float nx = sx * ca + cy * sa;
                        cy = cy * ca - sx * sa;
                        sx = nx;
                    }
                    sc -= 1.0;
                }
            }

            diff /= w;
        }
    }

    diff.rgb = clampHDRRange(diff.rgb);
    frag_color = diff;
}
