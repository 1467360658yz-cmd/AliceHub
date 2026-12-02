function(patch_file_checked rel old new label)
  set(path "${SOURCE_DIR}/${rel}")
  file(READ "${path}" source)
  string(FIND "${source}" "${new}" patched)
  if(NOT patched EQUAL -1)
    return()
  endif()
  string(FIND "${source}" "${old}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "Unexpected ${label} source")
  endif()
  string(REPLACE "${old}" "${new}" source "${source}")
  file(WRITE "${path}" "${source}")
endfunction()

# 1. Skip sending stale fullscreen_mode (display->desktop_mode) dimensions on UIKit
#    when restoring a fullscreen window from background; UIKit's authoritative window
#    size comes from the live UIView bounds via UIKit_UpdateWindowBorder / viewDidLayoutSubviews.
set(video_old [=[                /* Generate a mode change event here */
                if (resized) {
                    if (SDL_strcmp(_this->name, "Android") != 0 && SDL_strcmp(_this->name, "windows") != 0) {]=])
set(video_new [=[                /* Generate a mode change event here */
                if (resized) {
                    /* AliceHub: UIKit uses live view bounds, not stale display->desktop_mode. */
                    if (SDL_strcmp(_this->name, "Android") != 0 && SDL_strcmp(_this->name, "windows") != 0 && SDL_strcmp(_this->name, "uikit") != 0) {]=])
patch_file_checked("src/video/SDL_video.c" "${video_old}" "${video_new}" "SDL video fullscreen resize")

# 2. Keep SDL_Window dimensions synchronized with live UIKit view bounds whenever
#    UIKit_UpdateWindowBorder runs (e.g., on fullscreen restore from background).
set(uikit_old [=[#endif

    [viewcontroller.view setNeedsLayout];
    [viewcontroller.view layoutIfNeeded];
}]=])
set(uikit_new [=[#endif

    [viewcontroller.view setNeedsLayout];
    [viewcontroller.view layoutIfNeeded];

    /* AliceHub: sync SDL window dimensions with live UIKit view bounds on fullscreen restore. */
    const CGSize size = viewcontroller.view.bounds.size;
    int w = (int)size.width;
    int h = (int)size.height;
    if (w > 0 && h > 0) {
        SDL_SendWindowEvent(window, SDL_WINDOWEVENT_RESIZED, w, h);
    }
}]=])
patch_file_checked("src/video/uikit/SDL_uikitwindow.m" "${uikit_old}" "${uikit_new}" "SDL UIKit window border")
