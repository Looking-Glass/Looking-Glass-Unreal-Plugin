"""Build the live preview / Movie Render Queue test scene in a blank project.

Run as a Python commandlet with the settings in docs/live-quilt.md.
"""
import unreal as ue

tools = ue.AssetToolsHelpers.get_asset_tools()
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
root = '/Game/QuiltTest'
map_path = root + '/QuiltMap'
custom = ue.LookingGlassQualitySettings.Q_CUSTOM
if any(assets.does_asset_exist(root + '/' + name) for name in ('QuiltMap', 'Sweep', 'Raster', 'Path')):
    raise RuntimeError('Use a fresh test project. Existing /Game/QuiltTest assets will be preserved.')
if not levels.new_level(map_path):
    raise ValueError('Expected an empty project')


def spawn(cls, xyz, rotation=None):
    actor = actors.spawn_actor_from_class(cls, ue.Vector(*xyz), rotation or ue.Rotator())
    if not actor:
        raise RuntimeError('failed to spawn ' + str(cls))
    return actor


def mesh(shape, xyz, scale):
    actor = spawn(ue.StaticMeshActor, xyz)
    component = actor.get_component_by_class(ue.StaticMeshComponent)
    component.set_mobility(ue.ComponentMobility.MOVABLE)
    component.set_static_mesh(ue.load_asset('/Engine/BasicShapes/' + shape))
    actor.set_actor_scale3d(ue.Vector(*scale))
    return actor


# Objects at different depths make duplicate angles and reversed views visible.
mesh('Cube', (0, 0, -62), (4, 5, 0.1))
mesh('Cube', (100, 0, 0), (0.07, 5, 3))
mesh('Cube', (37, 49, -21), (0.4, 0.47, 0.72))
mesh('Cylinder', (-36, -47, -14), (0.37, 0.37, 0.86))
mesh('Sphere', (11, 0, 12), (0.59, 0.59, 0.59))
light = spawn(ue.DirectionalLight, (0, 0, 300), ue.Rotator(roll=0, pitch=-32, yaw=18))
light.get_component_by_class(ue.DirectionalLightComponent).set_mobility(ue.ComponentMobility.MOVABLE)
light.get_component_by_class(ue.DirectionalLightComponent).set_intensity(2.5)
light = spawn(ue.PointLight, (-52, 48, 53))
light.get_component_by_class(ue.PointLightComponent).set_mobility(ue.ComponentMobility.MOVABLE)
light.get_component_by_class(ue.PointLightComponent).set_light_color(ue.LinearColor(0.04, 0.5, 0.99, 1))
light.get_component_by_class(ue.PointLightComponent).set_intensity(35.0)

actor = spawn(ue.LookingGlassCapture, (0, 0, 0))
camera = actor.get_component_by_class(ue.LookingGlassCameraComponent)
camera.set_editor_property('tiling_quality', custom)
camera.set_editor_property('single_view_mode', True)
camera.set_editor_property('size', 110.0)
camera.set_editor_property('field_of_view', 24.0)
camera.set_editor_property('post_process_blend_weight', 1.0)
pp = camera.get_editor_property('post_process_settings')
for key in ['auto_exposure_min_brightness', 'auto_exposure_max_brightness']:
    pp.set_editor_property('override_' + key, True)
    pp.set_editor_property(key, 1.0)
camera.set_editor_property('post_process_settings', pp)
if not levels.save_current_level():
    raise ValueError('Failed to save map')

seq = tools.create_asset('Sweep', root, ue.LevelSequence, ue.LevelSequenceFactoryNew())
seq.set_display_rate(ue.FrameRate(24, 1))
seq.set_playback_start(0)
seq.set_playback_end(3)
actor_track = seq.add_possessable(actor)
camera_track = seq.add_possessable(camera)
camera_track.set_parent(actor_track)
cuts = seq.add_track(ue.MovieSceneCameraCutTrack)
cut = cuts.add_section()
cut.set_range(0, 3)
cut.set_camera_binding_id(seq.get_binding_id(actor_track))
# Exercise the interpolated camera state, including the spring arm and clipping planes.
for prop, values in [('FieldOfView', (24, 32, 21)), ('Size', (110, 100, 124))]:
    track = camera_track.add_track(ue.MovieSceneFloatTrack)
    track.set_property_name_and_path(prop, prop)
    section = track.add_section()
    section.set_range(0, 3)
    channel = section.get_channels_by_type(ue.MovieSceneScriptingFloatChannel)[0]
    for t, val in enumerate(values):
        channel.add_key(ue.FrameNumber(t), float(val))
if not assets.save_loaded_asset(seq, False):
    raise ValueError('Failed to save sequence')

for name, path_tracing in [('Raster', False), ('Path', True)]:
    config = tools.create_asset(name, root, ue.MoviePipelinePrimaryConfig, ue.MoviePipelinePrimaryConfigFactory())
    output = config.find_or_add_setting_by_class(ue.MoviePipelineOutputSetting)
    output.output_directory = ue.DirectoryPath('{project_dir}/Saved/Quilts/' + name)
    output.file_name_format = '{render_pass}.{frame_number}'
    # Odd-sized tiles leave padding along the top and right edges.
    output.output_resolution = ue.IntPoint(1048, 628)
    output.override_existing_output = True
    output.zero_pad_frame_numbers = 4
    config.find_or_add_setting_by_class(ue.MoviePipelineImageSequenceOutput_PNG)
    render = config.find_or_add_setting_by_class(ue.MoviePipelineLookingGlassQuiltPass)
    render.set_editor_property('tiling_settings', custom)
    render.set_editor_property('use_device_view_cone', False)
    render.set_editor_property('view_cone', 54.0)
    render.set_editor_property('use_path_tracing', path_tracing)
    render.set_editor_property('path_tracer_samples_per_view', 2)
    if not assets.save_loaded_asset(config, False):
        raise ValueError('Failed to save MRQ preset')
ue.log('Quilt test sequence and both MRQ presets saved under ' + root)
