#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Game/LookingGlassCameraComponent.h"
#include "Game/LookingGlassCapture.h"
#include "HAL/IConsoleManager.h"
#include "ILookingGlassRuntime.h"
#include "Misc/LookingGlassHelpers.h"
#include "Misc/ScopeExit.h"
#include "PreviewScene.h"
#include "Render/LookingGlassLiveQuilt.h"
#include "Render/LookingGlassViewportClient.h"
#include "RenderUtils.h"
#include "Templates/UnrealTemplate.h"
#include "TextureResource.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLookingGlassQuiltCameraWorldTest,
	"LookingGlass.Rendering.QuiltCameraWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLookingGlassQuiltCameraWorldTest::RunTest(const FString& Parameters)
{
	ILookingGlassRuntime& Runtime = ILookingGlassRuntime::Get();
	using FCameras = TArray<TWeakObjectPtr<ULookingGlassCameraComponent>>;
	TGuardValue<FCameras> RestoreEditor(Runtime.EditorLookingGlassCameras, FCameras());
	TGuardValue<FCameras> RestoreGame(Runtime.GameLookingGlassCameras, FCameras());

	FPreviewScene Preview(FPreviewScene::ConstructionValues().SetTransactional(false));
	FPreviewScene Job(FPreviewScene::ConstructionValues().SetTransactional(false));
	auto* EditorActor = Preview.GetWorld()->SpawnActor<ALookingGlassCapture>();
	auto* JobActor = Job.GetWorld()->SpawnActor<ALookingGlassCapture>();
	if (!TestNotNull(TEXT("Editor camera"), EditorActor) || !TestNotNull(TEXT("Queue camera"), JobActor))
	{
		return false;
	}
	// Simulate an active editor preview alongside a queue job running in PIE.
	Runtime.EditorLookingGlassCameras = { EditorActor->GetLookingGlassCamera() };
	Runtime.GameLookingGlassCameras = { JobActor->GetLookingGlassCamera() };
	TestTrue(TEXT("Preview keeps its camera"),
		LookingGlass::GetActiveLookingGlassCamera().Get() == EditorActor->GetLookingGlassCamera());
	TestTrue(TEXT("Queue fallback uses the job's camera"),
		LookingGlass::GetActiveLookingGlassCamera(Job.GetWorld()).Get() == JobActor->GetLookingGlassCamera());
	Runtime.GameLookingGlassCameras.Reset();
	TestFalse(TEXT("A missing job camera never borrows the preview"),
		LookingGlass::GetActiveLookingGlassCamera(Job.GetWorld()).IsValid());

	// A destroyed editor camera must not mask a valid game camera.
	TWeakObjectPtr<ULookingGlassCameraComponent> OldCamera = EditorActor->GetLookingGlassCamera();
	EditorActor->Destroy();
	Runtime.EditorLookingGlassCameras = { OldCamera };
	Runtime.GameLookingGlassCameras = { JobActor->GetLookingGlassCamera() };
	TestFalse(TEXT("The editor entry is stale"), OldCamera.IsValid());
	TestTrue(TEXT("A stale editor entry falls through to the game camera"),
		LookingGlass::GetActiveLookingGlassCamera().Get() == JobActor->GetLookingGlassCamera());
	TestTrue(TEXT("The stale entry is removed"), Runtime.EditorLookingGlassCameras.IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLookingGlassLiveQuiltCaptureTest,
	"LookingGlass.Rendering.LiveQuiltCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FLookingGlassLiveQuiltCaptureTest::RunTest(const FString& Parameters)
{
	if (!ULookingGlassCameraComponent::SupportsLiveQuilt())
	{
		AddInfo(TEXT("Skipping GPU comparison on an unsupported rendering configuration."));
		return true;
	}

	IConsoleVariable* Live = IConsoleManager::Get().FindConsoleVariable(TEXT("LookingGlass.LiveQuilt"));
	if (!TestNotNull(TEXT("Live quilt switch"), Live))
	{
		return false;
	}
	const int32 OriginalMode = Live->GetInt();
	ON_SCOPE_EXIT { Live->SetWithCurrentPriority(OriginalMode); };
	IConsoleVariable* RayTracedShadows = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Shadows"));
	const int32 OriginalShadows = RayTracedShadows ? RayTracedShadows->GetInt() : 0;
	ON_SCOPE_EXIT
	{
		if (RayTracedShadows)
		{
			RayTracedShadows->SetWithCurrentPriority(OriginalShadows);
		}
	};
	if (RayTracedShadows)
	{
		RayTracedShadows->SetWithCurrentPriority(0);
	}

	// Use an isolated scene so the test also works on engines older than the sample map.
	// The two objects sit on opposite sides of the focal plane to reveal tile order errors.
	FPreviewScene Scene(FPreviewScene::ConstructionValues().SetTransactional(false).SetLightRotation(FRotator(-30, 20, 0)));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	ALookingGlassCapture* Actor = Scene.GetWorld()->SpawnActor<ALookingGlassCapture>();
	if (!TestNotNull(TEXT("Cube mesh"), Cube) || !TestNotNull(TEXT("Test camera"), Actor))
	{
		return false;
	}
	for (int32 Side : { -1, 1 })
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>();
		Mesh->SetStaticMesh(Cube);
		Scene.AddComponent(Mesh, FTransform(FRotator(0, 15, 0), FVector(45, 48, 28) * Side, FVector(0.55)));
	}

	ULookingGlassCameraComponent* Camera = Actor->GetLookingGlassCamera();
	const FLookingGlassTilingQuality Tiling(TEXT("Custom"), 5, 3, 1048, 628, 1.0f, true);
	Camera->TilingQuality = ELookingGlassQualitySettings::Q_Custom;
	Camera->TilingValues = Tiling;
	Camera->bSingleViewMode = true;
	Camera->UpdateTilingProperties();
	if (!TestTrue(TEXT("Custom layout is active"), Camera->GetTilingValues() == Tiling))
	{
		return false;
	}

	FPostProcessSettings& PP = Camera->PostProcessSettings;
	Camera->PostProcessBlendWeight = 1.0f;
	PP.bOverride_AutoExposureMinBrightness = PP.bOverride_AutoExposureMaxBrightness = true;
	PP.AutoExposureMinBrightness = PP.AutoExposureMaxBrightness = 1.0f;
	PP.bOverride_DynamicGlobalIlluminationMethod = PP.bOverride_ReflectionMethod = true;
	PP.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	PP.ReflectionMethod = EReflectionMethod::None;

	auto MakeTarget = [&Tiling]()
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
		Target->InitCustomFormat(Tiling.QuiltW, Tiling.QuiltH, PF_A2B10G10R10, false);
		Target->UpdateResourceImmediate();
		return Target;
	};
	auto Read = [](UTextureRenderTarget2D* Target, TArray<FLinearColor>& Pixels)
	{
		return Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels)
			&& Pixels.Num() == Target->SizeX * Target->SizeY;
	};

	FLookingGlassViewportClient Viewport;
	const LookingGlass::Live::FLayout Layout(Tiling, 16384);
	TArray<FLinearColor> Reference, Batched;
	UTextureRenderTarget2D* Target = nullptr;
	PP.bOverride_MotionBlurAmount = true;
	PP.MotionBlurAmount = 0.5f;
	for (bool bMotionBlur : { false, true })
	{
		// Compare the padded priming path with a regular capture using the same setting.
		Camera->bEnableMotionBlur = bMotionBlur;
		Target = MakeTarget();
		Live->SetWithCurrentPriority(0);
		TestFalse(TEXT("Default capture bypasses batching"), Camera->TryRenderLiveQuilt(Target));
		Viewport.RenderToQuilt(Camera, Target);
		if (!TestTrue(TEXT("Read original capture"), Read(Target, Reference)))
		{
			return false;
		}
		// Starting from an empty target prevents a missing copy from passing the comparison.
		Target = MakeTarget();
		Live->SetWithCurrentPriority(1);
		if (!TestTrue(TEXT("Live renderer accepted the camera"), Camera->TryRenderLiveQuilt(Target))
			|| !TestTrue(TEXT("Read live capture"), Read(Target, Batched)))
		{
			return false;
		}

		double Worst = 0;
		for (int32 Index = 0; Index < Layout.Views; ++Index)
		{
			const FIntPoint Origin = Layout.Destination(Index);
			double Error = 0;
			float Min = 1, Max = 0;
			for (int32 Y = 0; Y < Layout.Tile.Y; ++Y)
			{
				for (int32 X = 0; X < Layout.Tile.X; ++X)
				{
					const int32 I = (Origin.Y + Y) * Tiling.QuiltW + Origin.X + X;
					const FLinearColor& A = Reference[I];
					const FLinearColor& B = Batched[I];
					Min = FMath::Min(Min, A.R);
					Max = FMath::Max(Max, A.R);
					Error += FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B);
				}
			}
			Error /= 3 * Layout.Tile.X * Layout.Tile.Y;
			Worst = FMath::Max(Worst, Error);
			if (Max - Min < 0.05f || Error > 0.001)
			{
				AddError(FString::Printf(TEXT("View %d (motion blur %d) contrast %.4f, normalized RGB error %.6f"), Index, bMotionBlur, Max - Min, Error));
			}
		}
		AddInfo(FString::Printf(TEXT("Compared %d views. Lowest RGB similarity %.5f%% (motion blur %d)"), Layout.Views, 100.0 * (1.0 - Worst), bMotionBlur));
	}
	Camera->bEnableMotionBlur = false;

	if (RayTracedShadows && IsRayTracingEnabled())
	{
		RayTracedShadows->SetWithCurrentPriority(1);
		TestFalse(TEXT("Ray-traced shadows keep regular capture"), Camera->TryRenderLiveQuilt(Target));
		RayTracedShadows->SetWithCurrentPriority(0);
	}
	PP.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
	TestFalse(TEXT("Lumen keeps regular capture"), Camera->TryRenderLiveQuilt(Target));
	PP.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::ScreenSpace;
	TestFalse(TEXT("Screen-space GI keeps regular capture"), Camera->TryRenderLiveQuilt(Target));
	PP.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	PP.bOverride_AutoExposureMethod = true;
	PP.AutoExposureMethod = AEM_Histogram;
	PP.AutoExposureMaxBrightness = 2.0f;
	TestFalse(TEXT("Adaptive exposure keeps regular capture"), Camera->TryRenderLiveQuilt(Target));
	PP.AutoExposureMaxBrightness = 1.0f;
	Live->SetWithCurrentPriority(0);
	TestFalse(TEXT("Switching back bypasses batching"), Camera->TryRenderLiveQuilt(Target));
	Viewport.RenderToQuilt(Camera, Target);
	TestTrue(TEXT("Regular capture works after live"), Read(Target, Reference));
	return !HasAnyErrors();
}

#endif
