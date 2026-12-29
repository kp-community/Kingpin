/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
/*
 * kppose.h: entity pose data (provisional).
 *
 * A module supplies the pose of a model for a scene entry in place of the pose the renderer would compute from the
 * entry's animation frames. The renderer stays in charge of drawing: it takes the pose with the scene, checks it
 * against the entry's model, and draws the entry as it draws any other, in every pass (opaque, reflection, translucent,
 * shell, shadow), with normals and culling bounds it derives from the posed points, leaving out the sub-objects the
 * entry hides (invisible_objects); an entry that hides every sub-object of its model is not posed.
 *
 * A pose (kppose_t) is a run of pieces: for each, the 3x4 rows that take a point of the model as the source frame shows
 * it (frame, oldframe, backlerp, as an entry's own) to the entry's space (its origin and angles; the renderer applies
 * neither the entry's scale nor an animation request to a posed entry). The entry's origin stays the body's place for
 * everything the renderer does by an entity's origin other than lighting (the distance its translucent entries are
 * sorted by, the reflection's line of sight); a module that lets a body travel moves the entry's origin with it and gives
 * its pieces from there. The entry's own frame still chooses what the model keys by frame (its emitters); the pose's
 * frame, oldframe and backlerp choose only the source points. One pose serves every entry that follows it:
 * KP_SceneEntityPose names the pose and the first piece of the run that the entry's model starts at. Without a binding,
 * a point of the model's piece p (as ModelPosePoints numbers it) goes with piece first + p of the pose. With a binding
 * for the model (re.SetModelPoseBinding) each point goes with up to four pieces of the run, counted from first, with
 * their weights, so a point of a hat or of a neck can follow a piece of another model of the same body.
 * KP_POSE_LIGHTORIGIN gives a point of the world from which the renderer lights every entry that follows the pose and
 * finds its shadow's ground, in place of each entry's origin, for a light point that is not the entry's origin. The
 * entry's model_lighting is the entry's, as the client filled it for the origin the entry had: the renderer reads its
 * lights from the light point but does not choose others, and a module that moves a body far changes it itself.
 *
 * Calls:
 *   KP_ScenePoseAdd     adds a pose to the scene being built; returns its handle in this scene (above 0), 0 when refused.
 *   KP_SceneEntityPose  makes the entry at index follow the pose from piece first; 1 done, 0 refused (also while the
 *                       loaded renderer has no SetEntityPoses: the entry then keeps its animation request).
 *   re.SetModelPoseBinding, re.ModelPosePoints (ref_gl/ref_ex.h): the binding of a model, and the model as a frame
 *     shows it (asked with an rpose_query_t) with where its pieces join each other and the pieces of the other models
 *     of the body it names; renderer slots a module calls directly (DOWNSTREAM.md, `re`), whose comments are their
 *     contract.
 *
 * When: KP_ScenePoseAdd and KP_SceneEntityPose work only while SceneAssembling or SceneAssembled registrants are being
 *   called (kpframe.h); otherwise they refuse. An entry index is that of KP_SceneEntity in the same call. A pose and
 *   the entries' references to it last for the scene: the next scene starts with none; a paused game draws the last
 *   scene again with its poses. The scene's poses are sent before each RenderFrame and end with it. A stereo frame
 *   has two scenes, and a module poses each.
 *   The binding and the query: any time on the main thread while a renderer is loaded (RendererLoaded), whether or not
 *   the entry is drawn. A binding lasts as long as the model it was given for stays loaded: every map registration
 *   frees the models (a change of the asset sources with a map in play brings one), and so does a renderer restart.
 *   Give it in MapRegistering, and after registering a model of your own. A model loaded again has a new handle, so
 *   a binding made for the old one is refused.
 * Registration: none of its own. The calls are made from a frame events registrant (registered in a start-up-list
 *   call, kpframe.h) and from the module's own start-up-list calls; nothing outlives a scene but the bindings, which
 *   the renderer owns. Engine part only: a module's renderer part makes no call of this point.
 * Order: the last call for an entry wins. A module can pose an entry another module or upstream added, and can undo a
 *   pose by setting the entry's anim to 0 (kpframe.h); it never writes another nonzero anim. Hiding an entry hides it
 *   posed or not. Upstream keeps re.SetEntityPoses for itself: the client sends the scene's poses with it before each
 *   RenderFrame, and a module's own call would replace them.
 * Names: no call of the point is named for a moment; its moments are kpframe.h's.
 * Threads: the main thread only.
 * Errors: no call ends by Com_Error; a refusal prints one line at the debug level of the log (at most one for each
 *   reason in a scene) and returns 0. The renderer refuses a pose it cannot use for an entry (section "Checks") without
 *   a call to the module: the entry is then drawn from its frame, oldframe and backlerp, without the animation request
 *   the pose reference replaced.
 * Arguments: pose and its pieces are the caller's and are copied before KP_ScenePoseAdd returns. The entries'
 *   origin, angles, frame, oldframe and skinnum came from a server or a demo (kpframe.h): a module that builds a pose from
 *   them checks them as network input (KP-RFC 0001 section 15). What re.ModelPosePoints gives comes from a model file,
 *   which a server can have sent: its counts are within the limits its slot states and each point's piece is -1 or
 *   below num_pieces, but the points are the file's, unchecked (they can be huge or not finite), and a join's centre is
 *   only known to be finite. A module checks them before it builds a pose from them or sizes or indexes anything of
 *   its own by them.
 * Checks the renderer makes (and refuses the pose for that entry when one fails): every number finite; each piece's
 *   translation within KP_POSE_MAX_COORD and its 3x3 part with a positive determinant (no mirror) and rows no longer
 *   than KP_POSE_MAX_SCALE; the lighting origin within KP_POSE_MAX_COORD; frame and oldframe inside the model's frames;
 *   backlerp in 0..1; the run long enough for the model's pieces from first (or for the binding's highest piece); a
 *   binding made for the model as it is now (its handle); the posed bounds finite. Limits: KP_POSE_MAX_PIECES pieces in
 *   a pose, KP_POSE_MAX_POSES poses and KP_POSE_MAX_SCENE_PIECES pieces in a scene, one reference for each entry. This
 *   renderer also draws an entry unposed when its model has more than 32768 points, when the frame's posed points, all
 *   entries together, would pass 262144, when the frame already has 512 posed results (one for each reference, model
 *   and hidden sub-objects), and when it has no memory for them.
 * Cost when unused: a scene in which no entry is posed costs one test of a count when it is cleared and one before each
 *   RenderFrame; the renderer tests one value for each entity it draws.
 * Detach: nothing to remove: what a scene holds goes with the scene; a binding goes with its model.
 * Absence: KP_HAVE_ENTITY_POSE_DATA is defined while these calls exist. The two scene calls accept only inside the
 *   frame events, so they need KP_HAVE_FRAME_EVENTS too. The renderer slots exist in every renderer of the same
 *   release; test them as `re` says (within re.size, not NULL).
 *
 * Provisional: the declarations above the block marked internal can change with an entry in the change section of
 * DOWNSTREAM.md and no transition period.
 */
#ifndef KPPOSE_H
#define KPPOSE_H

#define KP_HAVE_ENTITY_POSE_DATA	1

#define KP_POSE_MAX_PIECES			64			// in one pose
#define KP_POSE_MAX_POSES			64			// in one scene
#define KP_POSE_MAX_SCENE_PIECES	1024		// in one scene, all poses together
#define KP_POSE_MAX_COORD			65536.0f	// the largest translation of a piece
#define KP_POSE_MAX_SCALE			16.0f		// the longest row of a piece's 3x3 part

#define KP_POSE_LIGHTORIGIN			0x00000001	// kppose_t.lightorigin is set

typedef struct
{
	int				size;			// sizeof as the module was built: KPPOSE_INIT sets it
	int				num_pieces;		// 1 to KP_POSE_MAX_PIECES
	const float		(*pieces)[3][4];	// [num_pieces]: rows taking a point of the source frame to the entry's space
	int				frame, oldframe;	// the source frame, as an entry's own
	float			backlerp;		// 0 = frame, 1 = oldframe
	int				flags;			// KP_POSE_*
	float			lightorigin[3];	// KP_POSE_LIGHTORIGIN: in the world
} kppose_t;

#define KPPOSE_INIT	.size = (int)sizeof (kppose_t)

int		KP_ScenePoseAdd (const kppose_t *pose);		// SceneAssembling and SceneAssembled only: a handle above 0, 0 when refused
int		KP_SceneEntityPose (int index, int pose, int first);	// the entry at index follows pose from its piece first; 1 done, 0 refused

// ---- internal: not part of the extension point; may change at any time without an entry in DOWNSTREAM.md ----

void	KP_ScenePosesClear (void);	// V_ClearScene and CL_ClearState: the next scene starts with no pose (one test when none)
void	KP_ScenePosesSend (void);	// before each re.RenderFrame: the scene's poses to the renderer (one test when none)

#endif	// KPPOSE_H
