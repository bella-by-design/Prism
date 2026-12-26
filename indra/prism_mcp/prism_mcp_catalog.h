#pragma once

#include <boost/json.hpp>
#include <string>
#include <vector>

namespace PrismMCPCatalog
{
    struct ParamSpec
    {
        const char* name;
        const char* json_type; // "string", "integer", "number", "boolean", "array", "object", "any"
        const char* description;
        bool        required;
    };

    struct ToolSpec
    {
        const char*              tool_name;
        const char*              api_name;    // empty for built-in bridge meta-ops
        const char*              method_name; // bridge op or LLEventAPI method
        const char*              description;
        std::vector<ParamSpec>   params;
        bool                     allow_additional_props{ true };
    };

    inline const std::vector<ToolSpec>& getTools()
    {
        static const std::vector<ToolSpec> kTools = {
            // -----------------------------------------------------------------
            // Bridge Status & Runtime Introspection
            // -----------------------------------------------------------------
            {
                "PrismBridge_getStatus", "", "status",
                "Check whether Prism is running with PrismMCPEnabled, and return viewer version, startup state, login status, grid, region, PID, and RLVa status.",
                {}, false
            },
            {
                "PrismBridge_listRuntimeAPIs", "", "list_apis",
                "Query the live running Prism process for all registered LLEventAPI instances, their dispatch keys, and runtime operation metadata.",
                {}, false
            },

            // -----------------------------------------------------------------
            // PrismProfiler (GPU Frame Profile, Automated A/B, Render Diagnostics)
            // -----------------------------------------------------------------
            {
                "PrismProfiler_captureFrameProfile", "PrismProfiler", "captureFrameProfile",
                "Trigger a 1-frame OpenGL shader profile (GL_TIME_ELAPSED GPU timings, samples passed, triangles drawn, bind counts) and return the full JSON report.",
                {}, false
            },
            {
                "PrismProfiler_runABBenchmark", "PrismProfiler", "runABBenchmark",
                "Run an automated multi-frame A/B benchmark toggling a viewer control between value_a and value_b (with warmup, frame-time/FPS sampling, and optional 1-frame GPU shader profiles), restoring the original setting afterward.",
                {
                    { "key", "string", "Setting control name (e.g. 'PrismFastDepthCopy', 'RenderMegaDepthPrePass').", true },
                    { "value_a", "any", "Baseline control value for Phase A.", true },
                    { "value_b", "any", "Comparison control value for Phase B.", true },
                    { "group", "string", "Control group name (default 'SavedSettings').", false },
                    { "warmup_frames", "integer", "Number of warmup frames per phase (default 60).", false },
                    { "sample_frames", "integer", "Number of measured frames per phase (default 120).", false },
                    { "capture_profiles", "boolean", "Capture a 1-frame GPU shader profile at the end of Phase A and Phase B (default true).", false }
                }, false
            },
            {
                "PrismProfiler_getRenderDiagnostics", "PrismProfiler", "getRenderDiagnostics",
                "Return GPU/OpenGL renderer info, detected VRAM, Mega-Arena vertex/index capacities, BC7 GPU compressor & disk-cache stats, reflection probe counts, and active frame-limiter settings.",
                {}, false
            },

            // -----------------------------------------------------------------
            // PrismCamera (Deterministic Zero-Lag Camera Control)
            // -----------------------------------------------------------------
            {
                "PrismCamera_getPose", "PrismCamera", "getPose",
                "Return exact camera position (agent and global), look/up/left axes, quaternion, FOV (degrees/radians), clip planes, and camera mode.",
                {}, false
            },
            {
                "PrismCamera_setPose", "PrismCamera", "setPose",
                "Deterministically place the viewer camera at position [x,y,z] aimed at look_at [x,y,z] or direction [dx,dy,dz] with zero follow-cam animation lag for repeatable visual and GPU comparisons.",
                {
                    { "position", "array", "Camera eye position [x, y, z] in agent/region coordinates.", true },
                    { "look_at", "array", "Target focus point [x, y, z] in agent/region coordinates.", false },
                    { "direction", "array", "Forward look direction vector [dx, dy, dz] if look_at is omitted.", false },
                    { "fov_deg", "number", "Vertical field of view in degrees (10..140).", false }
                }, false
            },
            {
                "PrismCamera_resetToAvatar", "PrismCamera", "resetToAvatar",
                "Release deterministic camera override and restore default FOV and standard avatar follow camera.",
                {}, false
            },

            // -----------------------------------------------------------------
            // PrismScene (Region, Parcel, Nearby Avatars & Scene Objects)
            // -----------------------------------------------------------------
            {
                "PrismScene_getRegionAndParcel", "PrismScene", "getRegionAndParcel",
                "Return current simulator region metrics (time dilation, sim FPS, physics FPS, script EPS, agent/object counts) and current parcel details (land impact/prims, permissions, flags).",
                {}, false
            },
            {
                "PrismScene_listNearbyAvatars", "PrismScene", "listNearbyAvatars",
                "List nearby avatars with UUID, name, distance, visual complexity (ARC), impostor/jellydoll state, attachment count, and attachment triangle count.",
                {
                    { "max_distance", "number", "Maximum distance in meters from agent (default 256).", false }
                }, false
            },
            {
                "PrismScene_listNearbyObjects", "PrismScene", "listNearbyObjects",
                "List nearby in-world objects/linksets filtered and sorted by triangle count, prim count, or distance.",
                {
                    { "radius", "number", "Search radius in meters around agent (default 64).", false },
                    { "limit", "integer", "Maximum objects to return (1..500, default 50).", false },
                    { "sort_by", "string", "Sort order: 'triangles', 'distance', or 'prims' (default 'triangles').", false },
                    { "roots_only", "boolean", "Aggregate by linkset root object (default true).", false },
                    { "modifiable_only", "boolean", "Only include objects modifiable by the current agent (default false).", false },
                    { "scripted_only", "boolean", "Only include objects flagged as containing active scripts (default false).", false },
                    { "include_attachments", "boolean", "Include avatar attachments in results (default false).", false }
                }, false
            },
            {
                "PrismScene_inspectObject", "PrismScene", "inspectObject",
                "Inspect an in-world linkset by object_id UUID, returning all child prims, triangle counts, transforms, permissions, texture UUIDs, and GLTF PBR material UUIDs per face.",
                {
                    { "object_id", "string", "Target root or child prim UUID.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // PrismLSL (In-World & Inventory LSL Read, Compile, Control & Output)
            // -----------------------------------------------------------------
            {
                "PrismLSL_listObjectInventory", "PrismLSL", "listObjectInventory",
                "Request and list all task inventory items (including LSL scripts, permissions, and running state) inside an in-world prim.",
                {
                    { "object_id", "string", "UUID of the rezzed in-world prim.", true }
                }, false
            },
            {
                "PrismLSL_readScript", "PrismLSL", "readScript",
                "Read full UTF-8 LSL script source from an agent inventory script item or a modifiable in-world prim script (requires Modify & Copy permissions).",
                {
                    { "item_id", "string", "UUID of the script inventory item.", true },
                    { "object_id", "string", "UUID of the containing in-world prim (omit for agent inventory scripts).", false }
                }, false
            },
            {
                "PrismLSL_saveAndCompileScript", "PrismLSL", "saveAndCompileScript",
                "Upload and compile LSL source ('mono' or 'lsl2') into an agent inventory script or modifiable in-world prim script, returning compilation status and structured line/column error diagnostics.",
                {
                    { "item_id", "string", "UUID of the script inventory item.", true },
                    { "source", "string", "Complete UTF-8 LSL script source code to compile.", true },
                    { "object_id", "string", "UUID of the containing in-world prim (omit for agent inventory scripts).", false },
                    { "target", "string", "VM target: 'mono' (default, 64KB) or 'lsl2' (16KB LSO).", false },
                    { "running", "boolean", "Whether a task script in an in-world prim should be set running after compile.", false }
                }, false
            },
            {
                "PrismLSL_createScript", "PrismLSL", "createScript",
                "Create a new LSL script in agent inventory (folder_id or default Scripts folder) or inside a modifiable in-world prim (object_id), and optionally upload & compile initial source.",
                {
                    { "name", "string", "Name for the new script (default 'New Script').", false },
                    { "source", "string", "Optional initial UTF-8 LSL source code to compile immediately.", false },
                    { "object_id", "string", "Target modifiable in-world prim UUID (omit to create in agent inventory).", false },
                    { "folder_id", "string", "Target agent inventory folder UUID when object_id is omitted.", false },
                    { "target", "string", "VM target: 'mono' (default) or 'lsl2'.", false },
                    { "running", "boolean", "Initial running state for in-world prim scripts (default true).", false }
                }, false
            },
            {
                "PrismLSL_setScriptRunning", "PrismLSL", "setScriptRunning",
                "Start or stop an LSL script inside a modifiable in-world prim.",
                {
                    { "object_id", "string", "UUID of the containing in-world prim.", true },
                    { "item_id", "string", "UUID of the script item inside the prim.", true },
                    { "running", "boolean", "True to set running, false to stop.", true }
                }, false
            },
            {
                "PrismLSL_resetScript", "PrismLSL", "resetScript",
                "Reset an LSL script inside a modifiable in-world prim.",
                {
                    { "object_id", "string", "UUID of the containing in-world prim.", true },
                    { "item_id", "string", "UUID of the script item inside the prim.", true }
                }, false
            },
            {
                "PrismLSL_getScriptOutput", "PrismLSL", "getScriptOutput",
                "Read recent DEBUG_CHANNEL runtime/syntax errors, llOwnerSay telemetry, and object chat captured while the MCP bridge is active.",
                {
                    { "limit", "integer", "Maximum recent messages to return (1..256, default 50).", false },
                    { "channel_filter", "string", "Filter by 'all' (default), 'debug' (DEBUG_CHANNEL), or 'owner' (llOwnerSay).", false },
                    { "object_id", "string", "Optional emitting object UUID filter.", false },
                    { "clear", "boolean", "Clear captured buffer after reading (default false).", false }
                }, false
            },

            // -----------------------------------------------------------------
            // LLStats (Frame Recording, Rolling FPS, Frame Time, Jitter, Memory)
            // -----------------------------------------------------------------
            {
                "LLStats_getPerfData", "LLStats", "getPerfData",
                "Query Prism's 200-period frame recording buffer for rolling FPS, frame_time_ms, do_frame_time_us, normalized jitter, texture VRAM usage, and inventory fetch timings.",
                {}, false
            },

            // -----------------------------------------------------------------
            // LLViewerControl (Debug Settings Read / Write / Toggle / Enumerate)
            // -----------------------------------------------------------------
            {
                "LLViewerControl_get", "LLViewerControl", "get",
                "Read the current value, type, and comment of a viewer control variable in a control group (e.g. group='SavedSettings', key='RenderMegaDepthPrePass').",
                {
                    { "group", "string", "Control group ('SavedSettings', 'PerAccount', 'CrashSettings', 'WarningSettings', 'Global').", true },
                    { "key", "string", "Control variable name.", true }
                }, false
            },
            {
                "LLViewerControl_set", "LLViewerControl", "set",
                "Set a viewer control variable in 'group' to 'value' (or omit 'value' to reset to its default value).",
                {
                    { "group", "string", "Control group (typically 'SavedSettings').", true },
                    { "key", "string", "Control variable name.", true },
                    { "value", "any", "New boolean, integer, float, string, or array value (omit to reset to default).", false }
                }, false
            },
            {
                "LLViewerControl_set_notation", "LLViewerControl", "set_notation",
                "Set a TYPE_LLSD viewer control variable by parsing 'value' as LLSD notation.",
                {
                    { "group", "string", "Control group name.", true },
                    { "key", "string", "Control variable name.", true },
                    { "value", "string", "LLSD notation string.", true }
                }, false
            },
            {
                "LLViewerControl_toggle", "LLViewerControl", "toggle",
                "Toggle a boolean viewer control variable in 'group'.",
                {
                    { "group", "string", "Control group (typically 'SavedSettings').", true },
                    { "key", "string", "Boolean control variable name.", true }
                }, false
            },
            {
                "LLViewerControl_groups", "LLViewerControl", "groups",
                "Return an array of all valid LLControlGroup names in the viewer.",
                {}, false
            },
            {
                "LLViewerControl_vars", "LLViewerControl", "vars",
                "List non-sensitive control variables (name, type, value, comment) in the specified control group.",
                {
                    { "group", "string", "Control group name (e.g. 'SavedSettings').", true }
                }, false
            },

            // -----------------------------------------------------------------
            // LLViewerWindow (COLOR / DEPTH Screenshots & Window Reshape)
            // -----------------------------------------------------------------
            {
                "LLViewerWindow_saveSnapshot", "LLViewerWindow", "saveSnapshot",
                "Capture and save a viewer screenshot ('COLOR' or 'DEPTH') to disk with optional custom dimensions and UI/HUD visibility flags.",
                {
                    { "filename", "string", "Absolute destination file path (e.g. .png or .bmp).", true },
                    { "width", "integer", "Optional output width in pixels (defaults to current raw window width).", false },
                    { "height", "integer", "Optional output height in pixels (defaults to current raw window height).", false },
                    { "showui", "boolean", "Include 2D UI floaters/menus in capture (default true; pass false for pure 3D QA).", false },
                    { "showhud", "boolean", "Include worn HUD attachments in capture (default true; pass false for pure 3D QA).", false },
                    { "rebuild", "boolean", "Force geometry rebuild before capture (default false).", false },
                    { "type", "string", "Layer type: 'COLOR' (default) or 'DEPTH' (uppercase).", false }
                }, false
            },
            {
                "LLViewerWindow_requestReshape", "LLViewerWindow", "requestReshape",
                "Resize the viewer rendering window to width 'w' and height 'h' in pixels.",
                {
                    { "w", "integer", "Target window width in pixels.", true },
                    { "h", "integer", "Target window height in pixels.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // LLPipeline (Render Types, Render Features & Info Displays)
            // -----------------------------------------------------------------
            {
                "LLPipeline_toggleRenderTypes", "LLPipeline", "toggleRenderTypes",
                "Toggle one or more LLPipeline render types by name (e.g. ['surfacePatch', 'volume', 'avatar', 'particles', 'clouds', 'grass', 'trees', 'alpha', 'water', 'sky']).",
                {
                    { "types", "array", "Array of render type name strings to toggle.", true }
                }, false
            },
            {
                "LLPipeline_hasRenderType", "LLPipeline", "hasRenderType",
                "Check whether a named LLPipeline render type is currently enabled.",
                {
                    { "type", "string", "Render type name string.", true }
                }, false
            },
            {
                "LLPipeline_disableAllRenderTypes", "LLPipeline", "disableAllRenderTypes",
                "Turn off all LLPipeline render types.",
                {}, false
            },
            {
                "LLPipeline_enableAllRenderTypes", "LLPipeline", "enableAllRenderTypes",
                "Turn on all LLPipeline render types.",
                {}, false
            },
            {
                "LLPipeline_toggleRenderFeatures", "LLPipeline", "toggleRenderFeatures",
                "Toggle one or more LLPipeline debug render features by name.",
                {
                    { "features", "array", "Array of render debug feature strings to toggle.", true }
                }, false
            },
            {
                "LLPipeline_hasRenderFeature", "LLPipeline", "hasRenderFeature",
                "Check whether a named LLPipeline debug render feature is enabled.",
                {
                    { "feature", "string", "Render feature name string.", true }
                }, false
            },
            {
                "LLPipeline_disableAllRenderFeatures", "LLPipeline", "disableAllRenderFeatures",
                "Disable all LLPipeline debug render features.",
                {}, false
            },
            {
                "LLPipeline_enableAllRenderFeatures", "LLPipeline", "enableAllRenderFeatures",
                "Enable all LLPipeline debug render features.",
                {}, false
            },
            {
                "LLPipeline_toggleRenderInfoDisplays", "LLPipeline", "toggleRenderInfoDisplays",
                "Toggle one or more on-screen render debug info displays by name.",
                {
                    { "displays", "array", "Array of info display name strings to toggle.", true }
                }, false
            },
            {
                "LLPipeline_hasRenderInfoDisplay", "LLPipeline", "hasRenderInfoDisplay",
                "Check whether a named on-screen render debug info display is active.",
                {
                    { "display", "string", "Info display name string.", true }
                }, false
            },
            {
                "LLPipeline_disableAllRenderInfoDisplays", "LLPipeline", "disableAllRenderInfoDisplays",
                "Turn off all on-screen render debug info displays.",
                {}, false
            },
            {
                "LLPipeline_enableAllRenderInfoDisplays", "LLPipeline", "enableAllRenderInfoDisplays",
                "Turn on all on-screen render debug info displays.",
                {}, false
            },

            // -----------------------------------------------------------------
            // LLAgent (Teleport, Movement, Autopilot, Sit, Touch, Animations)
            // -----------------------------------------------------------------
            {
                "LLAgent_getID", "LLAgent", "getID",
                "Return the logged-in agent's UUID.",
                {}, false
            },
            {
                "LLAgent_getPosition", "LLAgent", "getPosition",
                "Return the agent's current region [x,y,z], global [x,y,z], euler {roll,pitch,yaw}, and quaternion [x,y,z,w] orientation.",
                {}, false
            },
            {
                "LLAgent_requestTeleport", "LLAgent", "requestTeleport",
                "Teleport the agent to regionname at coordinates (x, y, z).",
                {
                    { "regionname", "string", "Destination region name.", true },
                    { "x", "number", "Region X coordinate (0..256).", true },
                    { "y", "number", "Region Y coordinate (0..256).", true },
                    { "z", "number", "Region Z altitude in meters.", true },
                    { "skip_confirmation", "boolean", "Dispatch teleport directly without confirmation prompt (default true).", false }
                }, false
            },
            {
                "LLAgent_requestSit", "LLAgent", "requestSit",
                "Request the agent to sit on an object specified by obj_uuid or nearest to region position {x,y,z}.",
                {
                    { "obj_uuid", "string", "UUID of object to sit on.", false },
                    { "position", "object", "Fallback region position map {x, y, z}.", false }
                }, true
            },
            {
                "LLAgent_requestStand", "LLAgent", "requestStand",
                "Request the agent to stand up.",
                {}, false
            },
            {
                "LLAgent_requestTouch", "LLAgent", "requestTouch",
                "Touch an in-world object by obj_uuid (or nearest to position {x,y,z}) on optional face index.",
                {
                    { "obj_uuid", "string", "UUID of object to touch.", false },
                    { "position", "object", "Fallback region position map {x, y, z}.", false },
                    { "face", "integer", "Face index to touch (default 0).", false }
                }, true
            },
            {
                "LLAgent_resetAxes", "LLAgent", "resetAxes",
                "Orient the agent toward a fixed direction (optional lookat [x, y, z]).",
                {
                    { "lookat", "array", "Optional target direction vector [x, y, z].", false }
                }, false
            },
            {
                "LLAgent_startAutoPilot", "LLAgent", "startAutoPilot",
                "Walk or fly the agent via autopilot to target_global [x, y, z].",
                {
                    { "target_global", "array", "Target global coordinates [x, y, z].", true },
                    { "stop_distance", "number", "Maximum stop distance in meters.", false },
                    { "target_rotation", "array", "Optional target quaternion [x, y, z, w].", false },
                    { "rotation_threshold", "number", "Target angle threshold in radians.", false },
                    { "allow_flying", "boolean", "Allow flying during autopilot (default true).", false }
                }, true
            },
            {
                "LLAgent_getAutoPilot", "LLAgent", "getAutoPilot",
                "Query current state of the agent autopilot system.",
                {}, false
            },
            {
                "LLAgent_startFollowPilot", "LLAgent", "startFollowPilot",
                "Follow a target avatar using autopilot by leader_id UUID or avatar_name.",
                {
                    { "leader_id", "string", "UUID of target avatar to follow.", false },
                    { "avatar_name", "string", "Name of target avatar to follow.", false },
                    { "allow_flying", "boolean", "Allow flying while following (default true).", false },
                    { "stop_distance", "number", "Stop distance in meters.", false }
                }, false
            },
            {
                "LLAgent_setAutoPilotTarget", "LLAgent", "setAutoPilotTarget",
                "Update target_global [x, y, z] for a running autopilot movement.",
                {
                    { "target_global", "array", "Updated global target coordinates [x, y, z].", true }
                }, false
            },
            {
                "LLAgent_stopAutoPilot", "LLAgent", "stopAutoPilot",
                "Stop active autopilot movement.",
                {
                    { "user_cancel", "boolean", "Act as user cancellation (default false).", false }
                }, false
            },
            {
                "LLAgent_lookAt", "LLAgent", "lookAt",
                "Direct agent head/eye lookAt attention at obj_uuid or region position {x,y,z} (type=0 clears).",
                {
                    { "type", "integer", "LookAt attention type integer (0 to clear).", true },
                    { "obj_uuid", "string", "Target object or avatar UUID.", false },
                    { "position", "object", "Target region position {x, y, z}.", false }
                }, true
            },
            {
                "LLAgent_getGroups", "LLAgent", "getGroups",
                "Return the list of Second Life groups the agent belongs to.",
                {}, false
            },
            {
                "LLAgent_setCameraParams", "LLAgent", "setCameraParams",
                "Configure LSL-style follow camera parameters (camera_pos, focus_pos, distance, lag, pitch) and activate follow cam.",
                {
                    { "camera_pos", "array", "Camera region position [x, y, z].", false },
                    { "focus_pos", "array", "Focus region position [x, y, z].", false },
                    { "distance", "number", "Follow distance in meters.", false },
                    { "camera_pitch", "number", "Pitch angle in degrees.", false },
                    { "camera_lag", "number", "Camera lag in seconds.", false },
                    { "focus_lag", "number", "Focus lag in seconds.", false }
                }, true
            },
            {
                "LLAgent_setFollowCamActive", "LLAgent", "setFollowCamActive",
                "Activate or deactivate scripted follow camera mode.",
                {
                    { "active", "boolean", "True to activate follow camera, false to deactivate.", true }
                }, false
            },
            {
                "LLAgent_removeCameraParams", "LLAgent", "removeCameraParams",
                "Clear scripted follow camera parameters.",
                {}, false
            },
            {
                "LLAgent_playAnimation", "LLAgent", "playAnimation",
                "Play an animation item by inventory item_id UUID (locally or in-world).",
                {
                    { "item_id", "string", "Inventory item UUID of the animation.", true },
                    { "inworld", "boolean", "Broadcast animation in-world (default true; false plays locally).", false }
                }, false
            },
            {
                "LLAgent_stopAnimation", "LLAgent", "stopAnimation",
                "Stop playing an animation specified by inventory item_id UUID.",
                {
                    { "item_id", "string", "Inventory item UUID of the animation.", true }
                }, false
            },
            {
                "LLAgent_getAnimationInfo", "LLAgent", "getAnimationInfo",
                "Return duration, loop status, joint count, and priority info for an animation inventory item_id.",
                {
                    { "item_id", "string", "Inventory item UUID of the animation.", true }
                }, false
            },
            {
                "LLAgent_getNearbyAvatarsList", "LLAgent", "getNearbyAvatarsList",
                "Return nearby avatars via LLAgent listener (optional dist radius).",
                {
                    { "dist", "number", "Optional search radius in meters.", false }
                }, false
            },
            {
                "LLAgent_getNearbyObjectsList", "LLAgent", "getNearbyObjectsList",
                "Return nearby objects via LLAgent listener (optional dist radius).",
                {
                    { "dist", "number", "Optional search radius in meters.", false }
                }, false
            },
            {
                "LLAgent_getAttachedObjectsList", "LLAgent", "getAttachedObjectsList",
                "Return the list of objects currently attached to the agent's avatar.",
                {}, false
            },
            {
                "LLAgent_getAgentScreenPos", "LLAgent", "getAgentScreenPos",
                "Project an avatar's world position (avatar_id or self) into 2D viewer screen coordinates {x, y}.",
                {
                    { "avatar_id", "string", "Optional target avatar UUID (defaults to self).", false }
                }, false
            },
            {
                "LLAgent_getCamera", "LLAgent", "getCamera",
                "Query camera mode and vectors from LLAgent listener.",
                {}, false
            },

            // -----------------------------------------------------------------
            // LLTeleportHandler & LLURLDispatcher
            // -----------------------------------------------------------------
            {
                "LLTeleportHandler_teleport", "LLTeleportHandler", "teleport",
                "Invoke low-level teleport handler by regionname or global/region coordinates.",
                {
                    { "regionname", "string", "Destination region name.", false },
                    { "x", "number", "X coordinate.", false },
                    { "y", "number", "Y coordinate.", false },
                    { "z", "number", "Z coordinate.", false }
                }, true
            },
            {
                "LLURLDispatcher_dispatch", "LLURLDispatcher", "dispatch",
                "Dispatch a secondlife:///app/... or SLURL string inside the viewer.",
                {
                    { "url", "string", "secondlife:// SLURL or SLAPP URI.", true },
                    { "trusted", "boolean", "Whether to treat as trusted internal dispatch.", false }
                }, true
            },
            {
                "LLURLDispatcher_dispatchRightClick", "LLURLDispatcher", "dispatchRightClick",
                "Dispatch a SLURL as if right-clicked on a hot link.",
                {
                    { "url", "string", "secondlife:// SLURL or SLAPP URI.", true }
                }, false
            },
            {
                "LLURLDispatcher_dispatchFromTextEditor", "LLURLDispatcher", "dispatchFromTextEditor",
                "Dispatch a SLURL as if activated from a text editor.",
                {
                    { "url", "string", "secondlife:// SLURL or SLAPP URI.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // LLChatBar & GroupChat
            // -----------------------------------------------------------------
            {
                "LLChatBar_sendChat", "LLChatBar", "sendChat",
                "Send a chat message to the simulator on a channel >= 0 ('whisper', 'normal', or 'shout').",
                {
                    { "message", "string", "Chat message text to send.", true },
                    { "channel", "integer", "Chat channel >= 0 (default 0).", false },
                    { "type", "string", "Chat volume: 'whisper', 'normal' (default), or 'shout'.", false }
                }, false
            },
            {
                "GroupChat_startGroupChat", "GroupChat", "startGroupChat",
                "Start or open a group chat session for group_id UUID.",
                {
                    { "group_id", "string", "Target group UUID.", true }
                }, false
            },
            {
                "GroupChat_leaveGroupChat", "GroupChat", "leaveGroupChat",
                "Leave an open group chat session for group_id UUID.",
                {
                    { "group_id", "string", "Target group UUID.", true }
                }, false
            },
            {
                "GroupChat_sendGroupIM", "GroupChat", "sendGroupIM",
                "Send a message to a group IM session for group_id UUID.",
                {
                    { "group_id", "string", "Target group UUID.", true },
                    { "message", "string", "IM text to send.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // LLInventory
            // -----------------------------------------------------------------
            {
                "LLInventory_getItemsInfo", "LLInventory", "getItemsInfo",
                "Return detailed metadata for an array of inventory item or folder UUIDs in item_ids.",
                {
                    { "item_ids", "array", "Array of inventory item or category UUID strings.", true }
                }, false
            },
            {
                "LLInventory_getFolderTypeNames", "LLInventory", "getFolderTypeNames",
                "Return all standard Second Life inventory folder type names.",
                {}, false
            },
            {
                "LLInventory_getAssetTypeNames", "LLInventory", "getAssetTypeNames",
                "Return all standard Second Life asset type names.",
                {}, false
            },
            {
                "LLInventory_getBasicFolderID", "LLInventory", "getBasicFolderID",
                "Return the root category UUID for a named basic folder type (e.g. 'Textures', 'Scripts', 'Objects', 'My Outfits', 'Notecards').",
                {
                    { "ft_name", "string", "Basic folder type name.", true }
                }, false
            },
            {
                "LLInventory_getDirectDescendants", "LLInventory", "getDirectDescendants",
                "List direct child folders ('categories') and items ('items') inside folder_id UUID.",
                {
                    { "folder_id", "string", "Parent inventory folder UUID.", true }
                }, false
            },
            {
                "LLInventory_collectDescendantsIf", "LLInventory", "collectDescendantsIf",
                "Search descendants under folder_id matching optional name substring, description substring, asset type, link filter, and limit.",
                {
                    { "folder_id", "string", "Root inventory folder UUID to search under.", true },
                    { "name", "string", "Optional case-sensitive/substring match on item name.", false },
                    { "desc", "string", "Optional substring match on item description.", false },
                    { "type", "string", "Optional asset type string filter (e.g. 'lsltext', 'texture', 'object').", false },
                    { "limit", "integer", "Optional result count cap.", false },
                    { "filter_links", "string", "'INCLUDE_LINKS' (default), 'EXCLUDE_LINKS', or 'ONLY_LINKS'.", false }
                }, false
            },

            // -----------------------------------------------------------------
            // LLAppearance & LLGesture
            // -----------------------------------------------------------------
            {
                "LLAppearance_wearOutfit", "LLAppearance", "wearOutfit",
                "Wear an outfit specified by folder_id UUID or folder_name (replace or append to current outfit).",
                {
                    { "folder_id", "string", "Outfit folder UUID.", false },
                    { "folder_name", "string", "Outfit folder name if folder_id is omitted.", false },
                    { "append", "boolean", "True to append to current outfit, false to replace (default false).", false }
                }, false
            },
            {
                "LLAppearance_wearItems", "LLAppearance", "wearItems",
                "Wear an array of inventory item UUIDs (items_id).",
                {
                    { "items_id", "array", "Array of wearable/attachment inventory item UUID strings.", true },
                    { "replace", "boolean", "Replace existing items of the same wearable type.", true }
                }, false
            },
            {
                "LLAppearance_detachItems", "LLAppearance", "detachItems",
                "Detach or take off an array of worn inventory item UUIDs (items_id).",
                {
                    { "items_id", "array", "Array of inventory item UUID strings to detach.", true }
                }, false
            },
            {
                "LLAppearance_getOutfitsList", "LLAppearance", "getOutfitsList",
                "Return a map of all outfit folders (UUID -> name) in My Outfits.",
                {}, false
            },
            {
                "LLAppearance_getOutfitItems", "LLAppearance", "getOutfitItems",
                "Return all items (name, wearable_type, is_worn) inside an outfit folder.",
                {
                    { "folder_id", "string", "Outfit folder UUID.", false },
                    { "folder_name", "string", "Outfit folder name.", false }
                }, true
            },
            {
                "LLGesture_getActiveGestures", "LLGesture", "getActiveGestures",
                "Return a map of all active gestures for the agent.",
                {}, false
            },
            {
                "LLGesture_isGesturePlaying", "LLGesture", "isGesturePlaying",
                "Check whether gesture item_id UUID is currently playing.",
                {
                    { "id", "string", "Gesture inventory item UUID.", true }
                }, false
            },
            {
                "LLGesture_startGesture", "LLGesture", "startGesture",
                "Play a gesture by inventory item UUID.",
                {
                    { "id", "string", "Gesture inventory item UUID.", true }
                }, false
            },
            {
                "LLGesture_stopGesture", "LLGesture", "stopGesture",
                "Stop a playing gesture by inventory item UUID.",
                {
                    { "id", "string", "Gesture inventory item UUID.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // LLFloaterReg, UI, LLWindow & LLNotifications (UI Inspection & Driving)
            // -----------------------------------------------------------------
            {
                "LLFloaterReg_getBuildMap", "LLFloaterReg", "getBuildMap",
                "Return all registered LLFloaterReg floater names and their backing XUI XML filenames.",
                {}, false
            },
            {
                "LLFloaterReg_showInstance", "LLFloaterReg", "showInstance",
                "Open/display a named viewer floater (e.g. 'preferences', 'build', 'inventory', 'world_map', 'mini_map', 'scene_load_stats').",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "key", "any", "Optional floater instance key.", false }
                }, false
            },
            {
                "LLFloaterReg_hideInstance", "LLFloaterReg", "hideInstance",
                "Hide/close a named viewer floater.",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "key", "any", "Optional floater instance key.", false }
                }, false
            },
            {
                "LLFloaterReg_toggleInstance", "LLFloaterReg", "toggleInstance",
                "Toggle visibility of a named viewer floater.",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "key", "any", "Optional floater instance key.", false }
                }, false
            },
            {
                "LLFloaterReg_toggleInstanceOrBringToFront", "LLFloaterReg", "toggleInstanceOrBringToFront",
                "Toggle a named viewer floater or bring it to the front if open.",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "key", "any", "Optional floater instance key.", false }
                }, false
            },
            {
                "LLFloaterReg_instanceVisible", "LLFloaterReg", "instanceVisible",
                "Return whether a named viewer floater is currently visible.",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "key", "any", "Optional floater instance key.", false }
                }, false
            },
            {
                "LLFloaterReg_clickButton", "LLFloaterReg", "clickButton",
                "Simulate clicking a child button inside a visible floater (financial/purchase floaters are blocked by security policy).",
                {
                    { "name", "string", "Registered floater name.", true },
                    { "button", "string", "Child button widget name.", true }
                }, false
            },
            {
                "UI_call", "UI", "call",
                "Invoke a registered XUI commit callback function with optional parameter (financial callbacks are blocked).",
                {
                    { "function", "string", "Registered CommitCallbackRegistry function name.", true },
                    { "parameter", "any", "Optional parameter passed to the callback.", false }
                }, false
            },
            {
                "UI_getValue", "UI", "getValue",
                "Read the current value of a UI control widget identified by XUI view path.",
                {
                    { "path", "string", "XUI view path (e.g. '/main_view/...').", true }
                }, false
            },
            {
                "UI_setSelectedByValue", "UI", "setSelectedByValue",
                "Select an entry by value on a combobox widget identified by XUI view path.",
                {
                    { "path", "string", "XUI combobox path.", true },
                    { "value", "any", "Option value to select.", true }
                }, false
            },
            {
                "LLWindow_getInfo", "LLWindow", "getInfo",
                "Return rect, visibility, enabled state, and type metadata for the UI view at 'path'.",
                {
                    { "path", "string", "XUI view path.", true }
                }, false
            },
            {
                "LLWindow_getPaths", "LLWindow", "getPaths",
                "List valid XUI LLView paths under optional 'under' base path.",
                {
                    { "under", "string", "Optional root XUI path to enumerate under.", false }
                }, false
            },
            {
                "LLWindow_getSubtree", "LLWindow", "getSubtree",
                "Return nested UI widget tree metadata under optional 'under' base path.",
                {
                    { "under", "string", "Optional base XUI path (recommended to avoid huge root dumps).", false }
                }, false
            },
            {
                "LLWindow_keyDown", "LLWindow", "keyDown",
                "Inject a keyDown event by keysym, keycode, or char with optional modifier mask ['CTL','ALT','SHIFT'].",
                {
                    { "keysym", "string", "Named key symbol (e.g. 'RETURN', 'ESCAPE', ' TAB').", false },
                    { "keycode", "integer", "Numeric keycode.", false },
                    { "char", "string", "Character string.", false },
                    { "mask", "array", "Optional array of modifier names ('CTL', 'ALT', 'SHIFT').", false }
                }, false
            },
            {
                "LLWindow_keyUp", "LLWindow", "keyUp",
                "Inject a keyUp release event by keysym, keycode, or char with optional modifier mask.",
                {
                    { "keysym", "string", "Named key symbol.", false },
                    { "keycode", "integer", "Numeric keycode.", false },
                    { "char", "string", "Character string.", false },
                    { "mask", "array", "Optional array of modifier names.", false }
                }, false
            },
            {
                "LLWindow_mouseDown", "LLWindow", "mouseDown",
                "Inject a mouse button press ('LEFT', 'MIDDLE', 'RIGHT') at UI 'path' or window (x, y).",
                {
                    { "button", "string", "'LEFT', 'MIDDLE', or 'RIGHT' (default 'LEFT').", false },
                    { "path", "string", "Target UI widget path (clicks widget center if x/y omitted).", false },
                    { "x", "integer", "Window X pixel coordinate.", false },
                    { "y", "integer", "Window Y pixel coordinate.", false },
                    { "mask", "array", "Optional modifier array.", false }
                }, false
            },
            {
                "LLWindow_mouseUp", "LLWindow", "mouseUp",
                "Inject a mouse button release ('LEFT', 'MIDDLE', 'RIGHT') at UI 'path' or window (x, y).",
                {
                    { "button", "string", "'LEFT', 'MIDDLE', or 'RIGHT' (default 'LEFT').", false },
                    { "path", "string", "Target UI widget path.", false },
                    { "x", "integer", "Window X pixel coordinate.", false },
                    { "y", "integer", "Window Y pixel coordinate.", false },
                    { "mask", "array", "Optional modifier array.", false }
                }, false
            },
            {
                "LLWindow_mouseMove", "LLWindow", "mouseMove",
                "Inject a mouse move event to UI 'path' center or window (x, y).",
                {
                    { "path", "string", "Target UI widget path.", false },
                    { "x", "integer", "Window X pixel coordinate.", false },
                    { "y", "integer", "Window Y pixel coordinate.", false },
                    { "mask", "array", "Optional modifier array.", false }
                }, false
            },
            {
                "LLWindow_mouseScroll", "LLWindow", "mouseScroll",
                "Inject a mouse wheel scroll event with integer 'clicks'.",
                {
                    { "clicks", "integer", "Scroll wheel clicks (positive scrolls down).", true }
                }, false
            },
            {
                "LLWindow_pasteText", "LLWindow", "pasteText",
                "Insert 'text' into the focused edit field (or optional target 'path').",
                {
                    { "text", "string", "Text string to insert.", true },
                    { "path", "string", "Optional focusable UI text widget path.", false }
                }, false
            },
            {
                "LLWindow_cut", "LLWindow", "cut",
                "Cut selected text from focused edit field (or optional 'path').",
                {
                    { "path", "string", "Optional focusable UI widget path.", false }
                }, false
            },
            {
                "LLWindow_copy", "LLWindow", "copy",
                "Copy selected text from focused edit field (or optional 'path').",
                {
                    { "path", "string", "Optional focusable UI widget path.", false }
                }, false
            },
            {
                "LLWindow_paste", "LLWindow", "paste",
                "Paste clipboard into focused edit field (or optional 'path').",
                {
                    { "path", "string", "Optional focusable UI widget path.", false }
                }, false
            },
            {
                "LLWindow_selectAll", "LLWindow", "selectAll",
                "Select all text in focused edit field (or optional 'path').",
                {
                    { "path", "string", "Optional focusable UI widget path.", false }
                }, false
            },
            {
                "LLNotifications_listChannels", "LLNotifications", "listChannels",
                "List registered viewer notification channels.",
                {}, false
            },
            {
                "LLNotifications_listChannelNotifications", "LLNotifications", "listChannelNotifications",
                "List active notifications on a named notification channel.",
                {
                    { "channel", "string", "Notification channel name.", true }
                }, false
            },
            {
                "LLNotifications_requestAdd", "LLNotifications", "requestAdd",
                "Post a viewer notification by template name, substitutions, and payload.",
                {
                    { "name", "string", "Notification template name (e.g. 'SystemMessageTip').", true },
                    { "substitutions", "object", "Template substitution map (e.g. {'MESSAGE': 'Hello'}).", false },
                    { "payload", "object", "Optional notification payload.", false }
                }, false
            },
            {
                "LLNotifications_respond", "LLNotifications", "respond",
                "Respond to an active notification by uuid and response map.",
                {
                    { "uuid", "string", "Notification UUID.", true },
                    { "response", "object", "Response map.", true }
                }, false
            },
            {
                "LLNotifications_cancel", "LLNotifications", "cancel",
                "Cancel an active notification by uuid.",
                {
                    { "uuid", "string", "Notification UUID.", true }
                }, false
            },
            {
                "LLNotifications_ignore", "LLNotifications", "ignore",
                "Configure ignore state for a notification template name.",
                {
                    { "name", "string", "Notification template name.", false },
                    { "ignore", "boolean", "Whether to ignore.", false }
                }, true
            },

            // -----------------------------------------------------------------
            // LLToolMgr, LLCommandDispatcher, LLMediaAPI, LLFloaterAbout, LLStartUp, LLAppViewer
            // -----------------------------------------------------------------
            {
                "LLToolMgr_openBuildFloater", "LLToolMgr", "openBuildFloater",
                "Open the Build/Edit tools floater.",
                {}, false
            },
            {
                "LLToolMgr_selectTool", "LLToolMgr", "selectTool",
                "Select an active build/manipulation tool in LLToolMgr.",
                {
                    { "tool", "string", "Tool identifier string.", true }
                }, true
            },
            {
                "LLCommandDispatcher_enumerate", "LLCommandDispatcher", "enumerate",
                "Enumerate all registered SLAPP command handlers and their untrusted/parameter metadata.",
                {}, false
            },
            {
                "LLCommandDispatcher_dispatch", "LLCommandDispatcher", "dispatch",
                "Dispatch a registered LLCommandHandler by cmd, params array, and query_map.",
                {
                    { "cmd", "string", "Command handler name.", true },
                    { "params", "array", "Positional path parameter strings.", false },
                    { "query_map", "object", "Query parameter key/value map.", false },
                    { "trusted", "boolean", "Dispatch as trusted internal caller (default true).", false }
                }, true
            },
            {
                "LLMediaAPI_getMediaInfo", "LLMediaAPI", "getMediaInfo",
                "Query URL, MIME type, and navigation state for a web media widget.",
                {
                    { "target", "string", "Media control target name or UUID.", false }
                }, true
            },
            {
                "LLMediaAPI_getPluginsList", "LLMediaAPI", "getPluginsList",
                "List active media plugin instances.",
                {}, false
            },
            {
                "LLFloaterAbout_getInfo", "LLFloaterAbout", "getInfo",
                "Return full viewer About/System/GL/CPU/OS/Network diagnostic info map.",
                {}, false
            },
            {
                "LLStartUp_getStateTable", "LLStartUp", "getStateTable",
                "Return the table of viewer EStartupState names.",
                {}, false
            },
            {
                "LLStartUp_postStartupState", "LLStartUp", "postStartupState",
                "Refresh StartupState listeners with the current startup state.",
                {}, false
            },
            {
                "LLAppViewer_requestQuit", "LLAppViewer", "requestQuit",
                "Request a clean, graceful shutdown of the Prism viewer (saves settings and logs out cleanly).",
                {}, false
            },

            // -----------------------------------------------------------------
            // PrismChat (Local/Channel Chat, 1-on-1 & Group IMs, Disk Transcripts)
            // -----------------------------------------------------------------
            {
                "PrismChat_sendChat", "PrismChat", "sendChat",
                "Send nearby local chat (channel 0) or positive/negative LSL channel chat as 'whisper', 'normal', or 'shout' (enforcing RLVa @sendchat/@sendchannel).",
                {
                    { "message", "string", "Chat message text to send.", true },
                    { "channel", "integer", "Chat channel (0 for nearby public chat, or any positive/negative LSL channel; default 0).", false },
                    { "type", "string", "Chat volume: 'whisper', 'normal' (default), or 'shout'.", false }
                }, false
            },
            {
                "PrismChat_sendIM", "PrismChat", "sendIM",
                "Resolve target avatar by UUID, username, legacy name, display name, or Contact Set alias (returning candidates without sending if ambiguous), open/activate the viewer IM tab, and send a 1-on-1 IM.",
                {
                    { "target", "string", "Recipient avatar UUID, username, legacy name, display name, or Contact Set alias.", true },
                    { "message", "string", "Instant message text to send.", true }
                }, false
            },
            {
                "PrismChat_startIM", "PrismChat", "startIM",
                "Open and activate a 1-on-1 IM conversation tab with a target avatar.",
                {
                    { "target", "string", "Recipient avatar UUID, username, legacy name, display name, or Contact Set alias.", true }
                }, false
            },
            {
                "PrismChat_closeIM", "PrismChat", "closeIM",
                "Close an active IM session by session_id or target avatar.",
                {
                    { "target", "string", "Target avatar UUID/name (optional if session_id is provided).", false },
                    { "session_id", "string", "Active IM session UUID (optional if target is provided).", false }
                }, false
            },
            {
                "PrismChat_sendTypingState", "PrismChat", "sendTypingState",
                "Send a 1-on-1 IM typing start or stop indicator to a target avatar.",
                {
                    { "target", "string", "Recipient avatar UUID, username, display name, or Contact Set alias.", true },
                    { "typing", "boolean", "True to send typing-start, false to send typing-stop (default true).", false }
                }, false
            },
            {
                "PrismChat_listIMSessions", "PrismChat", "listIMSessions",
                "List all open in-memory IM sessions (1-on-1, group, ad-hoc) with unread counts and transcript filenames.",
                {}, false
            },
            {
                "PrismChat_getIMHistory", "PrismChat", "getIMHistory",
                "Read live session messages and saved disk transcript history for an avatar, group, session_id, or transcript_file, clearing unread badges on active open sessions.",
                {
                    { "target", "string", "Avatar or joined group UUID/name (optional if session_id or transcript_file is specified).", false },
                    { "session_id", "string", "Active IM session UUID.", false },
                    { "transcript_file", "string", "Exact transcript base name from PrismChat_listTranscripts.", false },
                    { "include_disk_history", "boolean", "Include saved local disk transcript history (default true).", false },
                    { "search", "string", "Case-insensitive filter substring over sender and message text.", false },
                    { "limit", "integer", "Maximum recent messages to return (1..500, default 50).", false }
                }, false
            },
            {
                "PrismChat_getChatHistory", "PrismChat", "getChatHistory",
                "Read nearby local chat from the live session ring buffer and optionally from the saved local 'chat' disk transcript.",
                {
                    { "include_disk_history", "boolean", "Also load saved nearby chat transcript from disk (default false).", false },
                    { "source", "string", "Filter live messages by source: 'all' (default), 'agent', 'object', or 'system'.", false },
                    { "search", "string", "Case-insensitive substring filter.", false },
                    { "limit", "integer", "Maximum recent messages to return (1..500, default 80).", false }
                }, false
            },
            {
                "PrismChat_listTranscripts", "PrismChat", "listTranscripts",
                "List saved local chat and IM transcript files available on disk.",
                {
                    { "search", "string", "Case-insensitive filename filter.", false },
                    { "limit", "integer", "Maximum transcript entries to return (1..1000, default 100).", false }
                }, false
            },

            // -----------------------------------------------------------------
            // PrismSocial (Friends, Contact Sets, Avatar Lookup, Profiles, Teleports)
            // -----------------------------------------------------------------
            {
                "PrismSocial_resolveAvatar", "PrismSocial", "resolveAvatar",
                "Resolve a UUID, username, legacy name, display name, or Contact Set alias across friends, Contact Sets, active IMs, nearby avatars, and grid-wide AvatarPickerSearch.",
                {
                    { "query", "string", "Avatar name, Contact Set alias, username, or UUID to search.", true }
                }, false
            },
            {
                "PrismSocial_listFriends", "PrismSocial", "listFriends",
                "List friends with online status, display/username/legacy names, Contact Set tags, and granted/received permissions (see_online, see_on_map, modify_objects).",
                {
                    { "online_only", "boolean", "Only return currently online friends (default false).", false },
                    { "search", "string", "Optional name/alias filter.", false }
                }, false
            },
            {
                "PrismSocial_getAvatarProfile", "PrismSocial", "getAvatarProfile",
                "Fetch full avatar profile properties anywhere on the grid (SL & First Life bio, RezDay, partner, groups, picks, account/payment info, notes).",
                {
                    { "target", "string", "Avatar UUID, username, legacy name, display name, or Contact Set alias.", true }
                }, false
            },
            {
                "PrismSocial_offerTeleport", "PrismSocial", "offerTeleport",
                "Send a direct teleport offer (lure) to a target avatar without blocking on a viewer confirmation popup.",
                {
                    { "target", "string", "Invitee avatar UUID, username, display name, or Contact Set alias.", true },
                    { "message", "string", "Optional custom teleport invitation message.", false }
                }, false
            },
            {
                "PrismSocial_requestTeleport", "PrismSocial", "requestTeleport",
                "Send a direct teleport request to a target avatar without blocking on a viewer confirmation popup.",
                {
                    { "target", "string", "Target avatar UUID, username, display name, or Contact Set alias.", true },
                    { "message", "string", "Optional custom teleport request message.", false }
                }, false
            },
            {
                "PrismSocial_requestFriendship", "PrismSocial", "requestFriendship",
                "Send a direct friendship request to a target avatar without blocking on a viewer confirmation popup.",
                {
                    { "target", "string", "Target avatar UUID, username, display name, or Contact Set alias.", true },
                    { "message", "string", "Optional custom friendship request message.", false }
                }, false
            },
            {
                "PrismSocial_removeFriend", "PrismSocial", "removeFriend",
                "Terminate friendship with a friend (requires confirm=true).",
                {
                    { "target", "string", "Friend UUID, username, display name, or Contact Set alias.", true },
                    { "confirm", "boolean", "Must be true to confirm removing the friend.", true }
                }, false
            },
            {
                "PrismSocial_setFriendRights", "PrismSocial", "setFriendRights",
                "Update granted friend permissions (see_online, see_on_map, modify_objects) for a friend directly.",
                {
                    { "target", "string", "Friend UUID, username, display name, or Contact Set alias.", true },
                    { "see_online", "boolean", "Allow friend to see your online status.", false },
                    { "see_on_map", "boolean", "Allow friend to locate you on the world map.", false },
                    { "modify_objects", "boolean", "Allow friend to edit, delete, or take your objects.", false }
                }, false
            },

            // -----------------------------------------------------------------
            // PrismGroups (Active Group Tag, Group Info, Roles, Members, Join/Leave)
            // -----------------------------------------------------------------
            {
                "PrismGroups_listAgentGroups", "PrismGroups", "listAgentGroups",
                "List all groups the current agent belongs to, including active group ID/title, powers, and land contribution.",
                {}, false
            },
            {
                "PrismGroups_setActiveGroup", "PrismGroups", "setActiveGroup",
                "Activate a group tag by group_id UUID or joined group name (or 'none' to clear active group tag).",
                {
                    { "group", "string", "Joined group UUID, group name, or 'none'.", true }
                }, false
            },
            {
                "PrismGroups_getGroupInfo", "PrismGroups", "getGroupInfo",
                "Fetch group charter, founder, membership fee, open enrollment, member/role counts, and available group titles.",
                {
                    { "group", "string", "Group UUID or joined group name.", true }
                }, false
            },
            {
                "PrismGroups_listGroupRoles", "PrismGroups", "listGroupRoles",
                "Fetch all roles, role titles, descriptions, power bitmasks, and member counts for a group.",
                {
                    { "group", "string", "Group UUID or joined group name.", true }
                }, false
            },
            {
                "PrismGroups_listGroupMembers", "PrismGroups", "listGroupMembers",
                "Fetch paginated group member list with titles, online status, ownership, and land contribution.",
                {
                    { "group", "string", "Group UUID or joined group name.", true },
                    { "limit", "integer", "Max members to return (1..500, default 100).", false },
                    { "offset", "integer", "Pagination offset (default 0).", false }
                }, false
            },
            {
                "PrismGroups_joinGroup", "PrismGroups", "joinGroup",
                "Join a free open-enrollment group by group_id (groups charging an L$ fee are blocked by security policy).",
                {
                    { "group_id", "string", "Target group UUID.", true }
                }, false
            },
            {
                "PrismGroups_leaveGroup", "PrismGroups", "leaveGroup",
                "Leave a joined group (requires confirm=true).",
                {
                    { "group", "string", "Joined group UUID or group name.", true },
                    { "confirm", "boolean", "Must be true to confirm leaving the group.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // PrismWorld (Procedural Prims, Inventory Rez, Edits, Linking, DeRez)
            // -----------------------------------------------------------------
            {
                "PrismWorld_createPrim", "PrismWorld", "createPrim",
                "Create a new procedural prim in-world (box, cylinder, prism, sphere, torus, tube, ring) with optional transform, properties, and face material.",
                {
                    { "shape", "string", "Prim shape: 'box' (default), 'cylinder', 'prism', 'sphere', 'torus', 'tube', or 'ring'.", false },
                    { "position", "array", "Region coordinates [x, y, z] (defaults to 2m in front of agent).", false },
                    { "scale", "array", "Prim dimensions [sx, sy, sz] in meters (default [0.5, 0.5, 0.5]).", false },
                    { "rotation", "array", "Quaternion [qx, qy, qz, qw].", false },
                    { "rotation_euler_deg", "array", "Euler angles [rx, ry, rz] in degrees.", false },
                    { "material", "string", "Physics material: 'wood' (default), 'stone', 'metal', 'glass', 'flesh', 'plastic', or 'rubber'.", false },
                    { "hollow", "number", "Hollow fraction 0.0..0.95.", false },
                    { "name", "string", "Optional object name applied upon rez.", false },
                    { "description", "string", "Optional object description applied upon rez.", false },
                    { "physical", "boolean", "Enable physics upon rez.", false },
                    { "phantom", "boolean", "Enable phantom (non-colliding) flag upon rez.", false },
                    { "color", "array", "Initial RGB color [r, g, b] in 0..1.", false },
                    { "alpha", "number", "Initial opacity 0.0..1.0.", false },
                    { "texture_id", "string", "Initial diffuse texture UUID.", false },
                    { "fullbright", "boolean", "Enable fullbright on all faces.", false },
                    { "glow", "number", "Initial glow 0.0..1.0.", false }
                }, false
            },
            {
                "PrismWorld_rezFromInventory", "PrismWorld", "rezFromInventory",
                "Rez an object item from agent inventory into the current region (requires confirm=true if the object is no-copy).",
                {
                    { "item_id", "string", "Agent inventory object item UUID.", true },
                    { "position", "array", "Target region coordinates [x, y, z] (defaults to 2m in front of agent).", false },
                    { "confirm", "boolean", "Required true when rezzing a no-copy object.", false }
                }, false
            },
            {
                "PrismWorld_setObjectTransform", "PrismWorld", "setObjectTransform",
                "Move, rotate, and/or scale an in-world root or child prim.",
                {
                    { "object_id", "string", "Target in-world prim UUID.", true },
                    { "position", "array", "Region [x, y, z] (for root prim) or local offset [x, y, z] (for child prim).", false },
                    { "rotation", "array", "Quaternion [qx, qy, qz, qw].", false },
                    { "rotation_euler_deg", "array", "Euler angles [rx, ry, rz] in degrees.", false },
                    { "scale", "array", "Prim scale [sx, sy, sz] in meters.", false }
                }, false
            },
            {
                "PrismWorld_setObjectProperties", "PrismWorld", "setObjectProperties",
                "Set name, description, physical, phantom, temporary, or click_action on a prim, and read its floating hovertext.",
                {
                    { "object_id", "string", "Target in-world prim UUID.", true },
                    { "name", "string", "New object name.", false },
                    { "description", "string", "New object description.", false },
                    { "physical", "boolean", "Enable or disable physics.", false },
                    { "phantom", "boolean", "Enable or disable phantom.", false },
                    { "temporary", "boolean", "Enable or disable temporary-on-rez.", false },
                    { "click_action", "integer", "Click action code (0=Touch, 1=Sit, 2=Buy, 3=Pay, 4=Open, 5=Play, 6=OpenMedia, 7=Zoom).", false }
                }, false
            },
            {
                "PrismWorld_setObjectFaceMaterial", "PrismWorld", "setObjectFaceMaterial",
                "Set color, alpha, texture_id, fullbright, glow, shiny, repeats, offset, or rotation_deg on one face or all faces (-1) of a prim.",
                {
                    { "object_id", "string", "Target in-world prim UUID.", true },
                    { "face", "integer", "Face index (0..N-1), or -1 for all faces (default -1).", false },
                    { "color", "array", "RGB color [r, g, b] in 0.0..1.0.", false },
                    { "alpha", "number", "Opacity 0.0..1.0.", false },
                    { "texture_id", "string", "Texture asset/inventory UUID.", false },
                    { "fullbright", "boolean", "Fullbright flag.", false },
                    { "glow", "number", "Glow intensity 0.0..1.0.", false },
                    { "shiny", "string", "Shininess: 'none', 'low', 'medium', or 'high'.", false },
                    { "repeats", "array", "UV repeats [u, v].", false },
                    { "offset", "array", "UV offset [u, v].", false },
                    { "rotation_deg", "number", "Texture UV rotation in degrees.", false }
                }, false
            },
            {
                "PrismWorld_linkObjects", "PrismWorld", "linkObjects",
                "Link 2 or more owned, modifiable objects into a linkset (first UUID in object_ids becomes the root prim).",
                {
                    { "object_ids", "array", "Ordered array of prim UUIDs to link (first UUID = root prim).", true }
                }, false
            },
            {
                "PrismWorld_unlinkObjects", "PrismWorld", "unlinkObjects",
                "Unlink a linkset by root object_id or unlink specific prims by object_ids array.",
                {
                    { "object_id", "string", "Root prim UUID to completely unlink.", false },
                    { "object_ids", "array", "Array of prim UUIDs to unlink.", false }
                }, false
            },
            {
                "PrismWorld_giveInventoryToObject", "PrismWorld", "giveInventoryToObject",
                "Drop an agent inventory item into an in-world prim's task inventory (requires confirm=true for no-copy items).",
                {
                    { "object_id", "string", "Target in-world prim UUID.", true },
                    { "item_id", "string", "Agent inventory item UUID to transfer into prim contents.", true },
                    { "confirm", "boolean", "Required true when transferring a no-copy item.", false }
                }, false
            },
            {
                "PrismWorld_takeObject", "PrismWorld", "takeObject",
                "Take an owned in-world object (or copy=true for Take Copy) into agent inventory.",
                {
                    { "object_id", "string", "Target in-world object UUID.", true },
                    { "copy", "boolean", "True to Take Copy without removing the in-world object (default false).", false },
                    { "folder_id", "string", "Optional destination inventory folder UUID (defaults to Objects).", false }
                }, false
            },
            {
                "PrismWorld_returnObject", "PrismWorld", "returnObject",
                "Return an in-world object to its owner (requires confirm=true).",
                {
                    { "object_id", "string", "Target in-world object UUID.", true },
                    { "confirm", "boolean", "Must be true to confirm returning the object.", true }
                }, false
            },
            {
                "PrismWorld_deleteObject", "PrismWorld", "deleteObject",
                "Move an in-world object into the agent's Trash folder (requires confirm=true; permanent purge is never used).",
                {
                    { "object_id", "string", "Target in-world object UUID.", true },
                    { "confirm", "boolean", "Must be true to confirm moving the object to Trash.", true }
                }, false
            },

            // -----------------------------------------------------------------
            // PrismNav (walkTo, flyTo, moveToAvatar, faceAvatar, Map Track, RLVa)
            // -----------------------------------------------------------------
            {
                "PrismNav_walkTo", "PrismNav", "walkTo",
                "Auto-stand if seated (respecting @unsit), face [x, y, z], and walk via autopilot, blocking until arrival or timeout by default.",
                {
                    { "position", "array", "Target region coordinates [x, y, z].", true },
                    { "stop_distance", "number", "Arrival radius in meters (default 1.0).", false },
                    { "await_arrival", "boolean", "Wait until arrival or timeout before returning (default true).", false },
                    { "timeout_sec", "number", "Maximum wait time in seconds when await_arrival=true (default 25).", false }
                }, false
            },
            {
                "PrismNav_flyTo", "PrismNav", "flyTo",
                "Auto-stand if seated (respecting @unsit/@fly), enable flight, and fly to [x, y, z] via autopilot, blocking until arrival or timeout by default.",
                {
                    { "position", "array", "Target region coordinates [x, y, z].", true },
                    { "stop_distance", "number", "Arrival radius in meters (default 1.0).", false },
                    { "await_arrival", "boolean", "Wait until arrival or timeout before returning (default true).", false },
                    { "timeout_sec", "number", "Maximum wait time in seconds when await_arrival=true (default 25).", false }
                }, false
            },
            {
                "PrismNav_moveToAvatar", "PrismNav", "moveToAvatar",
                "Resolve a nearby avatar by name/alias/UUID and walk or fly within stop_distance of them.",
                {
                    { "target", "string", "Target avatar UUID, username, display name, or Contact Set alias.", true },
                    { "fly", "boolean", "Fly instead of walk (default false).", false },
                    { "stop_distance", "number", "Stopping distance in meters from avatar (default 2.0).", false },
                    { "await_arrival", "boolean", "Wait until arrival or timeout before returning (default true).", false },
                    { "timeout_sec", "number", "Maximum wait time in seconds (default 25).", false }
                }, false
            },
            {
                "PrismNav_turnTo", "PrismNav", "turnTo",
                "Rotate the agent body heading to face region coordinates [x, y, z].",
                {
                    { "position", "array", "Target region coordinates [x, y, z] to face.", true }
                }, false
            },
            {
                "PrismNav_faceAvatar", "PrismNav", "faceAvatar",
                "Resolve a nearby avatar by name/alias/UUID and rotate the agent body to face them.",
                {
                    { "target", "string", "Target avatar UUID, username, display name, or Contact Set alias.", true }
                }, false
            },
            {
                "PrismNav_stopMovement", "PrismNav", "stopMovement",
                "Stop any active autopilot movement and optionally stop flying.",
                {
                    { "stop_flying", "boolean", "Also turn off flight mode if flying (default false).", false }
                }, false
            },
            {
                "PrismNav_locateFriendOnMap", "PrismNav", "locateFriendOnMap",
                "Locate an online friend anywhere on the grid when granted map rights, returning global and estimated region coordinates.",
                {
                    { "target", "string", "Friend UUID, username, display name, or Contact Set alias.", true }
                }, false
            },
            {
                "PrismNav_getRlvStatus", "PrismNav", "getRlvStatus",
                "Return RLVa enabled state, version string, active behavioral restrictions, and per-object restriction breakdown.",
                {}, false
            },

            // -----------------------------------------------------------------
            // PrismInventory (Folders, Notecards, Rename/Move/Trash, Give Item)
            // -----------------------------------------------------------------
            {
                "PrismInventory_createFolder", "PrismInventory", "createFolder",
                "Create a new inventory folder under parent_id (defaults to My Inventory root).",
                {
                    { "name", "string", "Folder name to create.", true },
                    { "parent_id", "string", "Parent folder UUID (defaults to root My Inventory folder).", false }
                }, false
            },
            {
                "PrismInventory_createNotecard", "PrismInventory", "createNotecard",
                "Create a new notecard in agent inventory and optionally upload initial text contents in one step.",
                {
                    { "name", "string", "Notecard name (default 'New Note').", false },
                    { "description", "string", "Optional notecard description.", false },
                    { "folder_id", "string", "Destination folder UUID (defaults to Notecards system folder).", false },
                    { "text", "string", "Optional initial UTF-8 text body to upload into the notecard.", false }
                }, false
            },
            {
                "PrismInventory_readNotecard", "PrismInventory", "readNotecard",
                "Read the UTF-8 text contents of an agent inventory or in-world prim notecard.",
                {
                    { "item_id", "string", "Notecard inventory item UUID.", true },
                    { "object_id", "string", "Optional in-world prim UUID if reading a notecard inside an object.", false }
                }, false
            },
            {
                "PrismInventory_writeNotecard", "PrismInventory", "writeNotecard",
                "Save and upload new UTF-8 text contents to an existing agent inventory or in-world prim notecard.",
                {
                    { "item_id", "string", "Notecard inventory item UUID.", true },
                    { "text", "string", "Full UTF-8 text body to write.", true },
                    { "object_id", "string", "Optional in-world prim UUID if updating a task notecard.", false }
                }, false
            },
            {
                "PrismInventory_renameInventoryItem", "PrismInventory", "renameInventoryItem",
                "Rename an inventory item or non-system user folder.",
                {
                    { "item_id", "string", "Inventory item or folder UUID.", true },
                    { "new_name", "string", "New name.", true }
                }, false
            },
            {
                "PrismInventory_moveInventoryItem", "PrismInventory", "moveInventoryItem",
                "Move an inventory item or user folder into a destination folder.",
                {
                    { "item_id", "string", "Inventory item or folder UUID to move.", true },
                    { "new_parent_id", "string", "Destination parent folder UUID.", true }
                }, false
            },
            {
                "PrismInventory_deleteInventoryItem", "PrismInventory", "deleteInventoryItem",
                "Move an inventory item or user folder safely into Trash (items already in Trash cannot be purged over MCP).",
                {
                    { "item_id", "string", "Inventory item or folder UUID to move to Trash.", true }
                }, false
            },
            {
                "PrismInventory_giveInventory", "PrismInventory", "giveInventory",
                "Give an inventory item or folder to a target avatar (requires confirm=true for no-copy items).",
                {
                    { "item_id", "string", "Inventory item or folder UUID to give.", true },
                    { "target", "string", "Recipient avatar UUID, username, display name, or Contact Set alias.", true },
                    { "confirm", "boolean", "Required true when transferring a no-copy item.", false }
                }, false
            },

            // -----------------------------------------------------------------
            // Generic Escape Hatch for Any Future / Dynamic LLEventAPI Operation
            // -----------------------------------------------------------------
            {
                "PrismBridge_callEventAPI", "", "raw_call",
                "Invoke any safe viewer LLEventAPI by explicit 'api' name, 'method' name, and 'params' object (useful for newly added or plugin-registered LLEventAPIs discovered via PrismBridge_listRuntimeAPIs).",
                {
                    { "api", "string", "Target LLEventAPI name (e.g. 'LLStats').", true },
                    { "method", "string", "Operation name on that LLEventAPI (e.g. 'getPerfData').", true },
                    { "params", "object", "Arguments object passed to the operation.", false }
                }, false
            }
        };
        return kTools;
    }

    inline boost::json::object buildToolSchemaJson(const ToolSpec& spec)
    {
        boost::json::object schema;
        schema["type"] = "object";

        boost::json::object props;
        boost::json::array req;

        for (const auto& p : spec.params)
        {
            boost::json::object pObj;
            if (std::string(p.json_type) != "any")
            {
                pObj["type"] = p.json_type;
            }
            pObj["description"] = p.description;
            props[p.name] = std::move(pObj);
            if (p.required)
            {
                req.push_back(boost::json::value(p.name));
            }
        }

        schema["properties"] = std::move(props);
        if (!req.empty())
        {
            schema["required"] = std::move(req);
        }
        schema["additionalProperties"] = spec.allow_additional_props;

        boost::json::object tool;
        tool["name"] = spec.tool_name;
        tool["description"] = spec.description;
        tool["inputSchema"] = std::move(schema);
        return tool;
    }
}
