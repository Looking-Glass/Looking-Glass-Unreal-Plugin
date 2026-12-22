#pragma once

#include "CoreMinimal.h"

class ULookingGlassCameraComponent;
class UWorld;
class IMovieSceneCaptureInterface;
struct FLookingGlassBridge;

namespace LookingGlass
{
	/** UE 5.8 replaced the global post-engine-init delegate with an accessor. */
	LOOKINGGLASSRUNTIME_API FSimpleMulticastDelegate& GetPostEngineInitDelegate();

	/**
	 * @fn	UMovieSceneCapture* GetMovieSceneCapture();
	 *
	 * @brief	Gets movie scene capture
	 * 			It is using for check movie capture during capturing video
	 *
	 * @returns	Null if it fails, else the movie scene capture.
	 */

	LOOKINGGLASSRUNTIME_API IMovieSceneCaptureInterface* GetMovieSceneCapture();

	/** Returns the currently active LookingGlass camera (the one used for hologram rendering) */
	LOOKINGGLASSRUNTIME_API TWeakObjectPtr<ULookingGlassCameraComponent> GetActiveLookingGlassCamera();

	/** Limit selection to a render job's world when the editor preview is also active. */
	LOOKINGGLASSRUNTIME_API TWeakObjectPtr<ULookingGlassCameraComponent> GetActiveLookingGlassCamera(const UWorld* World);
};
