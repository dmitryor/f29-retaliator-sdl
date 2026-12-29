// a_catalogue.h: The mission object catalogue: in each mission, which classes
// of object are more than scenery, the group each joins when the scene is
// loaded, and the routine that sets each up.
#ifndef RETAL_A_CATALOGUE_H
#define RETAL_A_CATALOGUE_H

#include "s_objects.h"

// The catalogue, in the form the scene loader takes (s_objects.h).
// (ObjectDispatchTable, 4dec, and MissionSpawnLists, 4603.)
extern const SceneDispatchTable kMissionObjectDispatch;

#endif  // RETAL_A_CATALOGUE_H
