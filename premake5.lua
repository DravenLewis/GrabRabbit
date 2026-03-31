workspace "GrabRabbit"
    configurations { "Debug", "Release" }
    architecture "x64"
    startproject "GrabRabbitDemo"

-- Libraries ---------------------------------------------------------------------------------------------------
-- Place Holder Library Location, Place yours here, make it whatever you like.
local libraryRoot = "C:/Users/Developer/Desktop/RenderThingy/lib"

-- Library Locations Within the Library Root, change these to whatever you need.
local gladRoot = ("%s/glad"):format(libraryRoot);
local dearimguiRoot = ("%s/dearimgui"):format(libraryRoot);
local yyjsonRoot = ("%s/json"):format(libraryRoot);
local sdl3Root = ("%s/SDL3/x86_64-w64-mingw32"):format(libraryRoot)
-- End Libraries ------------------------------------------------------------------------------------------------
project "GrabRabbit"
    kind "StaticLib"
    language "C++"
    cppdialect "C++17"
    targetdir "bin/%{prj.name}/%{cfg.buildcfg}"
    objdir "bin-int/%{prj.name}/%{cfg.buildcfg}"
    targetextension ".a"

    files {
        "src/**.h",
        "src/**.cpp",
        ("%s/yyjson.c"):format(yyjsonRoot)
    }

    removefiles {
        "src/test/**.h",
        "src/test/**.cpp"
    }

    includedirs {
        "src",
        ("%s/include"):format(yyjsonRoot)
    }

project "GrabRabbitTests"
    kind "ConsoleApp"
    language "C++"
    cppdialect "C++17"
    targetdir "bin/%{prj.name}/%{cfg.buildcfg}"
    objdir "bin-int/%{prj.name}/%{cfg.buildcfg}"

    files {
        "src/test/**.h",
        "src/test/**.cpp"
    }

    includedirs {
        "src",
        ("%s/include"):format(yyjsonRoot)
    }

    links {
        "GrabRabbit"
    }

project "GrabRabbitDemo"
    kind "WindowedApp"
    language "C++"
    cppdialect "C++17"
    targetdir "bin/%{prj.name}/%{cfg.buildcfg}"
    objdir "bin-int/%{prj.name}/%{cfg.buildcfg}"

    files {
        "demo/**.h",
        "demo/**.cpp",
        ("%s/src/glad.c"):format(gladRoot),
        ("%s/**.cpp"):format(dearimguiRoot),
    }

    includedirs {
        "src",
        "demo",
        ("%s/json/include"):format(libraryRoot),
        ("%s/include"):format(sdl3Root),
        ("%s/include"):format(gladRoot),
        ("%s/include"):format(dearimguiRoot),
        ("%s/backends/include"):format(dearimguiRoot)
    }

    defines {
        "IMGUI_IMPL_OPENGL_LOADER_GLAD"
    }

    links {
        "GrabRabbit",
        "SDL3",
        "opengl32",
        "glu32"
    }

    libdirs {
        ("%s/lib"):format(sdl3Root)
    }

    filter "system:windows"
        postbuildcommands {
            'cmd /c xcopy /Q /E /Y /I "' .. path.translate(("%s/bin"):format(sdl3Root), "\\") .. '" "bin\\%{prj.name}\\%{cfg.buildcfg}" > nul'
        }
    filter {}

filter "configurations:Debug"
    symbols "On"
    defines { "DEBUG" }

filter "configurations:Release"
    optimize "On"
    defines { "NDEBUG" }

filter {}
