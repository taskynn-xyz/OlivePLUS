/***

    Olive - Non-Linear Video Editor
    Copyright (C) 2019  Olive Team

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.

***/

#include "config.h"

#include <QFile>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "panels/project.h"
#include "panels/panels.h"

#include "debug.h"

Config olive::CurrentConfig;
RuntimeConfig olive::CurrentRuntimeConfig;

Config::Config()
  : show_track_lines(true),
    scroll_zooms(false),
    edit_tool_selects_links(false),
    edit_tool_also_seeks(false),
    select_also_seeks(false),
    paste_seeks(true),
    img_seq_formats("jpg|jpeg|bmp|tiff|tif|psd|png|tga|jp2|gif"),
    rectified_waveforms(false),
    default_transition_length(30),
    timecode_view(olive::kTimecodeDrop),
    show_title_safe_area(false),
    use_custom_title_safe_ratio(false),
    custom_title_safe_ratio(1),
    enable_drag_files_to_timeline(true),
    autoscale_by_default(false),
    recording_mode(2),
    enable_seek_to_import(false),
    enable_audio_scrubbing(true),
    drop_on_media_to_replace(true),
    autoscroll(olive::AUTOSCROLL_PAGE_SCROLL),
    audio_rate(48000),
    hover_focus(false),
    project_view_type(olive::PROJECT_VIEW_TREE),
    set_name_with_marker(true),
    show_project_toolbar(true),
    previous_queue_size(3),
    previous_queue_type(olive::FRAME_QUEUE_TYPE_FRAMES),
    upcoming_queue_size(0.5),
    upcoming_queue_type(olive::FRAME_QUEUE_TYPE_SECONDS),
    playback_quality(1),
    playback_cache_ram_mb(512),
    playback_cache_disk_mb(2048),
    loop(false),
    seek_also_selects(false),
    auto_seek_to_beginning(true),
    effect_textbox_lines(3),
    hide_ofx_warning(false),
    use_software_fallback(false),
    gpu_acceleration(olive::kGPUAccelerationBalanced),
    render_threads(0),
    center_timeline_timecodes(true),
    waveform_resolution(64),
    thumbnail_resolution(120),
    add_default_effects_to_clips(true),
    invert_timeline_scroll_axes(true),
    style(olive::styling::kOliveDefaultDark),
    use_native_menu_styling(true),
    default_sequence_width(1920),
    default_sequence_height(1080),
    default_sequence_framerate(29.97),
    default_sequence_audio_frequency(48000),
    default_sequence_audio_channel_layout(3),
    locked_panels(false),
    ui_animations(true),
    ui_scale_percent(100),
    ui_animation_speed(1.0),
    ui_motion_blur(1.0),
    smooth_scrolling(true),
    smooth_scroll_ms(220),
    scroll_wheel_sensitivity(1.0),
    smooth_zooming(true),
    smooth_zoom_ms(180),
    zoom_wheel_sensitivity(1.0),
    zoom_around_cursor(true)
{}

int Config::playback_divider() const {
  int divider = qMax(1, playback_quality);

  // the preview resolution is the biggest single GPU cost, so the lightest level refuses to render above half size
  if (gpu_acceleration == olive::kGPUAccelerationLight) {
    divider = qMax(divider, 2);
  }

  return divider;
}

void Config::load(QString path) {
  QFile f(path);
  if (f.exists() && f.open(QIODevice::ReadOnly)) {
    QXmlStreamReader stream(&f);

    while (!stream.atEnd()) {
      stream.readNext();
      if (stream.isStartElement()) {
        if (stream.name() == "ShowTrackLines") {
          stream.readNext();
          show_track_lines = (stream.text() == "1");
        } else if (stream.name() == "ScrollZooms") {
          stream.readNext();
          scroll_zooms = (stream.text() == "1");
        } else if (stream.name() == "InvertTimelineScrollAxes") {
          stream.readNext();
          invert_timeline_scroll_axes = (stream.text() == "1");
        } else if (stream.name() == "EditToolSelectsLinks") {
          stream.readNext();
          edit_tool_selects_links = (stream.text() == "1");
        } else if (stream.name() == "EditToolAlsoSeeks") {
          stream.readNext();
          edit_tool_also_seeks = (stream.text() == "1");
        } else if (stream.name() == "SelectAlsoSeeks") {
          stream.readNext();
          select_also_seeks = (stream.text() == "1");
        } else if (stream.name() == "PasteSeeks") {
          stream.readNext();
          paste_seeks = (stream.text() == "1");
        } else if (stream.name() == "ImageSequenceFormats") {
          stream.readNext();
          img_seq_formats = stream.text().toString();
        } else if (stream.name() == "RectifiedWaveforms") {
          stream.readNext();
          rectified_waveforms = (stream.text() == "1");
        } else if (stream.name() == "DefaultTransitionLength") {
          stream.readNext();
          default_transition_length = stream.text().toInt();
        } else if (stream.name() == "TimecodeView") {
          stream.readNext();
          timecode_view = stream.text().toInt();
        } else if (stream.name() == "ShowTitleSafeArea") {
          stream.readNext();
          show_title_safe_area = (stream.text() == "1");
        } else if (stream.name() == "UseCustomTitleSafeRatio") {
          stream.readNext();
          use_custom_title_safe_ratio = (stream.text() == "1");
        } else if (stream.name() == "CustomTitleSafeRatio") {
          stream.readNext();
          custom_title_safe_ratio = stream.text().toDouble();
        } else if (stream.name() == "EnableDragFilesToTimeline") {
          stream.readNext();
          enable_drag_files_to_timeline = (stream.text() == "1");;
        } else if (stream.name() == "AutoscaleByDefault") {
          stream.readNext();
          autoscale_by_default = (stream.text() == "1");
        } else if (stream.name() == "RecordingMode") {
          stream.readNext();
          recording_mode = stream.text().toInt();
        } else if (stream.name() == "EnableSeekToImport") {
          stream.readNext();
          enable_seek_to_import = (stream.text() == "1");
        } else if (stream.name() == "AudioScrubbing") {
          stream.readNext();
          enable_audio_scrubbing = (stream.text() == "1");
        } else if (stream.name() == "DropFileOnMediaToReplace") {
          stream.readNext();
          drop_on_media_to_replace = (stream.text() == "1");
        } else if (stream.name() == "Autoscroll") {
          stream.readNext();
          autoscroll = stream.text().toInt();
        } else if (stream.name() == "AudioRate") {
          stream.readNext();
          audio_rate = stream.text().toInt();
        } else if (stream.name() == "HoverFocus") {
          stream.readNext();
          hover_focus = (stream.text() == "1");
        } else if (stream.name() == "ProjectViewType") {
          stream.readNext();
          project_view_type = stream.text().toInt();
        } else if (stream.name() == "SetNameWithMarker") {
          stream.readNext();
          set_name_with_marker = (stream.text() == "1");
        } else if (stream.name() == "ShowProjectToolbar") {
          stream.readNext();
          show_project_toolbar = (stream.text() == "1");
        } else if (stream.name() == "PreviousFrameQueueSize") {
          stream.readNext();
          previous_queue_size = stream.text().toDouble();
        } else if (stream.name() == "PreviousFrameQueueType") {
          stream.readNext();
          previous_queue_type = stream.text().toInt();
        } else if (stream.name() == "UpcomingFrameQueueSize") {
          stream.readNext();
          upcoming_queue_size = stream.text().toDouble();
        } else if (stream.name() == "UpcomingFrameQueueType") {
          stream.readNext();
          upcoming_queue_type = stream.text().toInt();
        } else if (stream.name() == "PlaybackQuality") {
          stream.readNext();
          playback_quality = qMax(1, stream.text().toInt());
        } else if (stream.name() == "PlaybackCacheRamMB") {
          stream.readNext();
          playback_cache_ram_mb = qMax(0, stream.text().toInt());
        } else if (stream.name() == "PlaybackCacheDiskMB") {
          stream.readNext();
          playback_cache_disk_mb = qMax(0, stream.text().toInt());
        } else if (stream.name() == "Loop") {
          stream.readNext();
          loop = (stream.text() == "1");
        } else if (stream.name() == "SeekAlsoSelects") {
          stream.readNext();
          seek_also_selects = (stream.text() == "1");
        } else if (stream.name() == "AutoSeekToBeginning") {
          stream.readNext();
          auto_seek_to_beginning = (stream.text() == "1");
        } else if (stream.name() == "CSSPath") {
          stream.readNext();
          css_path = stream.text().toString();
        } else if (stream.name() == "EffectTextboxLines") {
          stream.readNext();
          effect_textbox_lines = stream.text().toInt();
        } else if (stream.name() == "HideOFXWarning") {
          stream.readNext();
          hide_ofx_warning = (stream.text() == "1");
        } else if (stream.name() == "UseSoftwareFallback") {
          stream.readNext();
          use_software_fallback = (stream.text() == "1");
        } else if (stream.name() == "GPUAcceleration") {
          stream.readNext();
          gpu_acceleration = qBound(int(olive::kGPUAccelerationLight),
                                    stream.text().toInt(),
                                    int(olive::kGPUAccelerationAggressive));
        } else if (stream.name() == "RenderThreads") {
          stream.readNext();
          render_threads = qBound(0, stream.text().toInt(), 64);
        } else if (stream.name() == "GPUDevice") {
          stream.readNext();
          gpu_device = stream.text().toString();
        } else if (stream.name() == "CenterTimelineTimecodes") {
          stream.readNext();
          center_timeline_timecodes =  (stream.text() == "1");
        } else if (stream.name() == "PreferredAudioOutput") {
          stream.readNext();
          preferred_audio_output = stream.text().toString();
        } else if (stream.name() == "PreferredAudioInput") {
          stream.readNext();
          preferred_audio_input = stream.text().toString();
        } else if (stream.name() == "LanguageFile") {
          stream.readNext();
          language_file = stream.text().toString();
        } else if (stream.name() == "ThumbnailResolution") {
          stream.readNext();
          thumbnail_resolution = stream.text().toInt();
        } else if (stream.name() == "WaveformResolution") {
          stream.readNext();
          waveform_resolution = stream.text().toInt();
        } else if (stream.name() == "AddDefaultEffectsToClips") {
          stream.readNext();
          add_default_effects_to_clips = (stream.text() == "1");
        } else if (stream.name() == "Style") {
          stream.readNext();
          style = static_cast<olive::styling::Style>(stream.text().toInt());
        } else if (stream.name() == "NativeMenuStyling") {
          stream.readNext();
          use_native_menu_styling = (stream.text() == "1");
        } else if (stream.name() == "DefaultSequenceWidth") {
          stream.readNext();
          default_sequence_width = stream.text().toInt();
        } else if (stream.name() == "DefaultSequenceHeight") {
          stream.readNext();
          default_sequence_height = stream.text().toInt();
        } else if (stream.name() == "DefaultSequenceFrameRate") {
          stream.readNext();
          default_sequence_framerate = stream.text().toDouble();
        } else if (stream.name() == "DefaultSequenceAudioFrequency") {
          stream.readNext();
          default_sequence_audio_frequency = stream.text().toInt();
        } else if (stream.name() == "DefaultSequenceAudioLayout") {
          stream.readNext();
          default_sequence_audio_channel_layout = stream.text().toInt();
        } else if (stream.name() == "LockedPanels") {
          stream.readNext();
          locked_panels = (stream.text() == "1");
        } else if (stream.name() == "UIAnimations") {
          stream.readNext();
          ui_animations = (stream.text() == "1");
        } else if (stream.name() == "UIScalePercent") {
          stream.readNext();
          ui_scale_percent = qBound(75, stream.text().toInt(), 150);
        } else if (stream.name() == "UIAnimationSpeed") {
          stream.readNext();
          ui_animation_speed = qBound(0.25, stream.text().toDouble(), 3.0);
        } else if (stream.name() == "UIMotionBlur") {
          stream.readNext();
          ui_motion_blur = qBound(0.0, stream.text().toDouble(), 2.0);
        } else if (stream.name() == "SmoothScrolling") {
          stream.readNext();
          smooth_scrolling = (stream.text() == "1");
        } else if (stream.name() == "SmoothScrollMS") {
          stream.readNext();
          smooth_scroll_ms = qBound(30, stream.text().toInt(), 1000);
        } else if (stream.name() == "ScrollWheelSensitivity") {
          stream.readNext();
          scroll_wheel_sensitivity = qBound(0.25, stream.text().toDouble(), 3.0);
        } else if (stream.name() == "SmoothZooming") {
          stream.readNext();
          smooth_zooming = (stream.text() == "1");
        } else if (stream.name() == "SmoothZoomMS") {
          stream.readNext();
          smooth_zoom_ms = qBound(30, stream.text().toInt(), 1000);
        } else if (stream.name() == "ZoomWheelSensitivity") {
          stream.readNext();
          zoom_wheel_sensitivity = qBound(0.25, stream.text().toDouble(), 3.0);
        } else if (stream.name() == "ZoomAroundCursor") {
          stream.readNext();
          zoom_around_cursor = (stream.text() == "1");
        }
      }
    }
    if (stream.hasError()) {
      qCritical() << "Error parsing config XML." << stream.errorString();
    }

    f.close();
  }
}

void Config::save(QString path) {
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly)) {
    qCritical() << "Could not save configuration";
    return;
  }

  QXmlStreamWriter stream(&f);
  stream.setAutoFormatting(true);
  stream.writeStartDocument(); // doc
  stream.writeStartElement("Configuration"); // configuration

  stream.writeTextElement("Version", QString::number(olive::kSaveVersion));
  stream.writeTextElement("ShowTrackLines", QString::number(show_track_lines));
  stream.writeTextElement("ScrollZooms", QString::number(scroll_zooms));
  stream.writeTextElement("InvertTimelineScrollAxes", QString::number(invert_timeline_scroll_axes));
  stream.writeTextElement("EditToolSelectsLinks", QString::number(edit_tool_selects_links));
  stream.writeTextElement("EditToolAlsoSeeks", QString::number(edit_tool_also_seeks));
  stream.writeTextElement("SelectAlsoSeeks", QString::number(select_also_seeks));
  stream.writeTextElement("PasteSeeks", QString::number(paste_seeks));
  stream.writeTextElement("ImageSequenceFormats", img_seq_formats);
  stream.writeTextElement("RectifiedWaveforms", QString::number(rectified_waveforms));
  stream.writeTextElement("DefaultTransitionLength", QString::number(default_transition_length));
  stream.writeTextElement("TimecodeView", QString::number(timecode_view));
  stream.writeTextElement("ShowTitleSafeArea", QString::number(show_title_safe_area));
  stream.writeTextElement("UseCustomTitleSafeRatio", QString::number(use_custom_title_safe_ratio));
  stream.writeTextElement("CustomTitleSafeRatio", QString::number(custom_title_safe_ratio));
  stream.writeTextElement("EnableDragFilesToTimeline", QString::number(enable_drag_files_to_timeline));
  stream.writeTextElement("AutoscaleByDefault", QString::number(autoscale_by_default));
  stream.writeTextElement("RecordingMode", QString::number(recording_mode));
  stream.writeTextElement("EnableSeekToImport", QString::number(enable_seek_to_import));
  stream.writeTextElement("AudioScrubbing", QString::number(enable_audio_scrubbing));
  stream.writeTextElement("DropFileOnMediaToReplace", QString::number(drop_on_media_to_replace));
  stream.writeTextElement("Autoscroll", QString::number(autoscroll));
  stream.writeTextElement("AudioRate", QString::number(audio_rate));
  stream.writeTextElement("HoverFocus", QString::number(hover_focus));
  stream.writeTextElement("ProjectViewType", QString::number(project_view_type));
  stream.writeTextElement("SetNameWithMarker", QString::number(set_name_with_marker));
  stream.writeTextElement("ShowProjectToolbar", QString::number(panel_project->IsToolbarVisible()));
  stream.writeTextElement("PreviousFrameQueueSize", QString::number(previous_queue_size));
  stream.writeTextElement("PreviousFrameQueueType", QString::number(previous_queue_type));
  stream.writeTextElement("UpcomingFrameQueueSize", QString::number(upcoming_queue_size));
  stream.writeTextElement("UpcomingFrameQueueType", QString::number(upcoming_queue_type));
  stream.writeTextElement("PlaybackQuality", QString::number(playback_quality));
  stream.writeTextElement("PlaybackCacheRamMB", QString::number(playback_cache_ram_mb));
  stream.writeTextElement("PlaybackCacheDiskMB", QString::number(playback_cache_disk_mb));
  stream.writeTextElement("Loop", QString::number(loop));
  stream.writeTextElement("SeekAlsoSelects", QString::number(seek_also_selects));
  stream.writeTextElement("AutoSeekToBeginning", QString::number(auto_seek_to_beginning));
  stream.writeTextElement("CSSPath", css_path);
  stream.writeTextElement("EffectTextboxLines", QString::number(effect_textbox_lines));
  stream.writeTextElement("HideOFXWarning", QString::number(hide_ofx_warning));
  stream.writeTextElement("UseSoftwareFallback", QString::number(use_software_fallback));
  stream.writeTextElement("GPUAcceleration", QString::number(gpu_acceleration));
  stream.writeTextElement("RenderThreads", QString::number(render_threads));
  stream.writeTextElement("GPUDevice", gpu_device);
  stream.writeTextElement("CenterTimelineTimecodes", QString::number(center_timeline_timecodes));
  stream.writeTextElement("PreferredAudioOutput", preferred_audio_output);
  stream.writeTextElement("PreferredAudioInput", preferred_audio_input);
  stream.writeTextElement("LanguageFile", language_file);
  stream.writeTextElement("ThumbnailResolution", QString::number(thumbnail_resolution));
  stream.writeTextElement("WaveformResolution", QString::number(waveform_resolution));
  stream.writeTextElement("AddDefaultEffectsToClips", QString::number(add_default_effects_to_clips));
  stream.writeTextElement("Style", QString::number(style));
  stream.writeTextElement("NativeMenuStyling", QString::number(use_native_menu_styling));
  stream.writeTextElement("DefaultSequenceWidth", QString::number(default_sequence_width));
  stream.writeTextElement("DefaultSequenceHeight", QString::number(default_sequence_height));
  stream.writeTextElement("DefaultSequenceFrameRate", QString::number(default_sequence_framerate));
  stream.writeTextElement("DefaultSequenceAudioFrequency", QString::number(default_sequence_audio_frequency));
  stream.writeTextElement("DefaultSequenceAudioLayout", QString::number(default_sequence_audio_channel_layout));
  stream.writeTextElement("LockedPanels", QString::number(locked_panels));
  stream.writeTextElement("UIAnimations", QString::number(ui_animations));
  stream.writeTextElement("UIScalePercent", QString::number(ui_scale_percent));
  stream.writeTextElement("UIAnimationSpeed", QString::number(ui_animation_speed));
  stream.writeTextElement("UIMotionBlur", QString::number(ui_motion_blur));
  stream.writeTextElement("SmoothScrolling", QString::number(smooth_scrolling));
  stream.writeTextElement("SmoothScrollMS", QString::number(smooth_scroll_ms));
  stream.writeTextElement("ScrollWheelSensitivity", QString::number(scroll_wheel_sensitivity));
  stream.writeTextElement("SmoothZooming", QString::number(smooth_zooming));
  stream.writeTextElement("SmoothZoomMS", QString::number(smooth_zoom_ms));
  stream.writeTextElement("ZoomWheelSensitivity", QString::number(zoom_wheel_sensitivity));
  stream.writeTextElement("ZoomAroundCursor", QString::number(zoom_around_cursor));

  stream.writeEndElement(); // configuration
  stream.writeEndDocument(); // doc
  f.close();
}

RuntimeConfig::RuntimeConfig() :
  shaders_are_enabled(true),
  disable_blending(false)
{}
