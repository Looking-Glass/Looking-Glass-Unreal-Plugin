#include "Misc/LookingGlassHelpers.h"
#include "Game/LookingGlassCameraComponent.h"
#include "LookingGlassRuntime.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EngineVersionComparison.h"
#include "MovieSceneCaptureModule.h"

FSimpleMulticastDelegate& LookingGlass::GetPostEngineInitDelegate()
{
#if UE_VERSION_OLDER_THAN(5, 8, 0)
	return FCoreDelegates::OnPostEngineInit;
#else
	return FCoreDelegates::GetOnPostEngineInit();
#endif
}

IMovieSceneCaptureInterface* LookingGlass::GetMovieSceneCapture()
{
#if 0
	// Find the UMovieSceneCapture object.
	// It is always created in transient package, and with the same name.
	// Reference: FMovieSceneCaptureModule::CreateMovieSceneCapture, FSequencer::RenderMovieInternal:
	UMovieSceneCapture* MovieSceneCapture = FindObject<UMovieSceneCapture>((UObject*)GetTransientPackage(), *UMovieSceneCapture::MovieSceneCaptureUIName.ToString());
//	if (MovieSceneCapture != nullptr && MovieSceneCapture->bCaptiring)
	return MovieSceneCapture;
#else
	IMovieSceneCaptureInterface* ActiveCapture = IMovieSceneCaptureModule::Get().GetFirstActiveMovieSceneCapture();
	return ActiveCapture;
#endif
}

TWeakObjectPtr<ULookingGlassCameraComponent> LookingGlass::GetActiveLookingGlassCamera()
{
	return GetActiveLookingGlassCamera(nullptr);
}

TWeakObjectPtr<ULookingGlassCameraComponent> LookingGlass::GetActiveLookingGlassCamera(const UWorld* World)
{
	using FCamera = TWeakObjectPtr<ULookingGlassCameraComponent>;
	auto FindCamera = [World](TArray<FCamera>& Cameras) -> FCamera
	{
		Cameras.RemoveAll([](const FCamera& Camera) { return !Camera.IsValid(); });
		// The active camera is first. Ignore cameras that belong to a different job.
		for (const FCamera& Camera : Cameras)
		{
			if (!World || Camera->GetWorld() == World)
			{
				return Camera;
			}
		}
		return nullptr;
	};

	ILookingGlassRuntime& Runtime = ILookingGlassRuntime::Get();
#if WITH_EDITOR
	if (FCamera Camera = FindCamera(Runtime.EditorLookingGlassCameras); Camera.IsValid())
	{
		return Camera;
	}
#endif
	return FindCamera(Runtime.GameLookingGlassCameras);
}
