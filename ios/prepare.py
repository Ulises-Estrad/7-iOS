from pathlib import Path

def patch(path, before, after):
    p = Path(path)
    s = p.read_text()
    if before not in s:
        if after in s:
            return
        raise ValueError(f"{p}: missing {before}")
    p.write_text(s.replace(before, after, 1))

patch('sdk/CMakeLists.txt', 'find_package(SDL2 QUIET)', 'set(SDL2_FOUND TRUE)')
patch('sdk/CMakeLists.txt', '-framework AppKit', '-framework UIKit')
metal = 'sdk/libs/video/rsx_metal_backend.m'
patch(metal, 'static NSWindow*', 'static id')
patch(metal, 's_headless = 1;\n        rc = create_offscreen();', '''extern CAMetalLayer *SevenLayer(void);
        s_layer = SevenLayer();
        s_headless = !s_layer;
        if (s_layer) {
            s_layer.device = s_dev;
            s_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
            s_layer.drawableSize = CGSizeMake(s_width, s_height);
        }
        rc = s_headless ? create_offscreen() : 0;''')
patch('sdk/CMakeLists.txt', '-msse4.1', '# ARM64 uses the portable path')
