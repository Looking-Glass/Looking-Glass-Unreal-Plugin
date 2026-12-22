// Copyright 1998-2019 Epic Games, Inc. All Rights Reserved.

#include "Game/LookingGlassSceneCaptureComponent2D.h"
#include "Game/LookingGlassCapture.h"
#include "Misc/LookingGlassLog.h"

#include "Engine/Engine.h"
#include "EngineModule.h" // for GetRendererModule()
#include "HAL/IConsoleManager.h"

#include "SceneInterface.h"
#include "GameFramework/WorldSettings.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "Components/PrimitiveComponent.h"
#include "LegacyScreenPercentageDriver.h"
#include "Rendering/MotionVectorSimulation.h"
#include "GenerateMips.h"
#include "CanvasTypes.h"
#include "RenderGraphBuilder.h"

#include "Runtime/Launch/Resources/Version.h"

static bool NeedsSingleViewExposureHistory(const FSceneView& View)
{
	const auto& Family = *View.Family;
	if (!Family.EngineShowFlags.EyeAdaptation || !Family.EngineShowFlags.PostProcessing || Family.ExposureSettings.bFixed)
	{
		return false;
	}

	const auto& Settings = View.FinalPostProcessSettings;
	if (Settings.AutoExposureBiasCurve)
	{
		// A compensation curve can vary with scene luminance even if the range is locked.
		return true;
	}
	if (Settings.AutoExposureMinBrightness >= Settings.AutoExposureMaxBrightness)
	{
		return false;
	}

	// Honor UE's forced histogram, basic and manual modes as well as the camera.
	static const auto* MethodOverride = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.EyeAdaptation.MethodOverride"));
	const int32 Method = MethodOverride ? MethodOverride->GetValueOnGameThread() : -1;
	return Method == 1 || Method == 2 || (Method != 3 && Settings.AutoExposureMethod != AEM_Manual);
}

static bool SupportsLiveView(const FSceneView& View)
{
	const auto& Settings = View.FinalPostProcessSettings;
	// Screen-space GI samples the previous scene color. Independent runs
	// within a batch do not retain the single camera's full sweep history.
	if (Settings.DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::ScreenSpace)
	{
		static bool bReportedScreenSpaceGI = false;
		if (!bReportedScreenSpaceGI)
		{
			UE_LOG(LookingGlassLogRender, Display, TEXT("Screen-space global illumination requested. Using regular capture to preserve indirect lighting history."));
			bReportedScreenSpaceGI = true;
		}
		return false;
	}
	if (View.bForceCameraVisibilityReset && (View.Family->EngineShowFlags.MotionBlur
		|| Settings.ReflectionMethod == EReflectionMethod::ScreenSpace))
	{
		// A visibility reset would discard the history these effects need.
		static bool bReportedVisibilityReset = false;
		if (!bReportedVisibilityReset)
		{
			const TCHAR* Effect = View.Family->EngineShowFlags.MotionBlur ? TEXT("motion blur") : TEXT("screen-space reflections");
			UE_LOG(LookingGlassLogRender, Display, TEXT("This build cannot disable occlusion queries per view. Using regular capture to preserve %s history."), Effect);
			bReportedVisibilityReset = true;
		}
		return false;
	}
	if (Settings.DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::Lumen
		|| Settings.ReflectionMethod == EReflectionMethod::Lumen)
	{
		static bool bReportedLumen = false;
		if (!bReportedLumen)
		{
			UE_LOG(LookingGlassLogRender, Display, TEXT("Lumen requested. Using the camera's regular capture layout instead of live quilt batching."));
			bReportedLumen = true;
		}
		return false;
	}
	// The original single-view camera updates one exposure history in angle
	// order. Independent runs can develop visible brightness steps.
	if (NeedsSingleViewExposureHistory(View))
	{
		static bool bReportedExposure = false;
		if (!bReportedExposure)
		{
			UE_LOG(LookingGlassLogRender, Display, TEXT("Adaptive exposure requested. Using the camera's regular capture layout to preserve brightness across views."));
			bReportedExposure = true;
		}
		return false;
	}
	return true;
}

// This function is heavily based on SetupViewFamilyForSceneCapture() from SceneCaptureRendering.cpp
static bool SetupLookingGlassViewFamily(
	FSceneViewFamily& ViewFamily,
	USceneCaptureComponent2D* SceneCaptureComponent,
	const TArrayView<const FSceneCaptureViewInfo> Views,
	float MaxViewDistance,
	bool bCaptureSceneColor,
	bool bIsPlanarReflection,
	FPostProcessSettings* PostProcessSettings,
	float PostProcessBlendWeight,
	const AActor* ViewActor,
	TConstArrayView<int32> ViewStateIndices)
{
	check(!ViewFamily.GetScreenPercentageInterface());
	check(ViewStateIndices.IsEmpty() || ViewStateIndices.Num() == Views.Num());

	// Ensure that the views for this scene capture reflect any simulated camera motion for this frame
	TOptional<FTransform> PreviousTransform = FMotionVectorSimulation::Get().GetPreviousTransform(SceneCaptureComponent);
	FPlane ClipPlane = FPlane(SceneCaptureComponent->ClipPlaneBase, SceneCaptureComponent->ClipPlaneNormal.GetSafeNormal());

	// Only live histories move between runs. Queries from another angle can hide
	// newly visible objects or stall for readback.
	if (!ViewStateIndices.IsEmpty())
	{
		ViewFamily.EngineShowFlags.SetDisableOcclusionQueries(true);
	}

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		const FSceneCaptureViewInfo& SceneCaptureViewInfo = Views[ViewIndex];

		FSceneViewInitOptions ViewInitOptions;
		ViewInitOptions.SetViewRectangle(SceneCaptureViewInfo.ViewRect);
		ViewInitOptions.ViewFamily = &ViewFamily;
		ViewInitOptions.ViewActor = ViewActor;
		ViewInitOptions.ViewOrigin = SceneCaptureViewInfo.ViewLocation;
		ViewInitOptions.ViewRotationMatrix = SceneCaptureViewInfo.ViewRotationMatrix;
		ViewInitOptions.BackgroundColor = FLinearColor::Black;
		ViewInitOptions.OverrideFarClippingPlaneDistance = MaxViewDistance;
		ViewInitOptions.StereoPass = SceneCaptureViewInfo.StereoPass;
		ViewInitOptions.SceneViewStateInterface = SceneCaptureComponent->GetViewState(
			ViewStateIndices.IsEmpty() ? ViewIndex : ViewStateIndices[ViewIndex]);
		ViewInitOptions.ProjectionMatrix = SceneCaptureViewInfo.ProjectionMatrix;
		ViewInitOptions.LODDistanceFactor = FMath::Clamp(SceneCaptureComponent->LODDistanceFactor, .01f, 100.0f);

		if (ViewFamily.Scene->GetWorld() != nullptr && ViewFamily.Scene->GetWorld()->GetWorldSettings() != nullptr)
		{
			ViewInitOptions.WorldToMetersScale = ViewFamily.Scene->GetWorld()->GetWorldSettings()->WorldToMeters;
		}
#if ((ENGINE_MAJOR_VERSION < 5) || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 1))
		ViewInitOptions.StereoIPD = SceneCaptureViewInfo.StereoIPD * ( ViewInitOptions.WorldToMetersScale / 100.0f );
#endif
		

		if (bCaptureSceneColor)
		{
			ViewFamily.EngineShowFlags.PostProcessing = 0;
			ViewInitOptions.OverlayColor = FLinearColor::Black;
		}

		FSceneView* View = new FSceneView(ViewInitOptions);

		// UE 5.3-5.6 fix the flag to false in Shipping. Only reset visibility
		// if the project actually uses hardware queries. This also resets the
		// previous transform, so check for dependent effects below.
		if (!ViewStateIndices.IsEmpty() && !ViewFamily.EngineShowFlags.DisableOcclusionQueries)
		{
			static const auto* Queries = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowOcclusionQueries"));
			View->bForceCameraVisibilityReset = !Queries || Queries->GetInt() != 0;
		}

		View->bIsSceneCapture = true;
		View->bSceneCaptureUsesRayTracing = SceneCaptureComponent->bUseRayTracingIfEnabled;
		// Note: this has to be set before EndFinalPostprocessSettings
		View->bIsPlanarReflection = bIsPlanarReflection;
		// Needs to be reconfigured now that bIsPlanarReflection has changed.
		View->SetupAntiAliasingMethod();

		{
			if (PreviousTransform.IsSet())
			{
				View->PreviousViewTransform = PreviousTransform.GetValue();
			}

			View->bCameraCut = SceneCaptureComponent->bCameraCutThisFrame;

			if (SceneCaptureComponent->bEnableClipPlane)
			{
				View->GlobalClippingPlane = ClipPlane;
				// Jitter can't be removed completely due to the clipping plane
				View->bAllowTemporalJitter = false;
			}
		}

		// Since 5.4 the following code originated from GetShowOnlyAndHiddenComponents()
		check(SceneCaptureComponent);
		for (auto It = SceneCaptureComponent->HiddenComponents.CreateConstIterator(); It; ++It)
		{
			// If the primitive component was destroyed, the weak pointer will return NULL.
			UPrimitiveComponent* PrimitiveComponent = It->Get();
			if (PrimitiveComponent)
			{
#if ENGINE_MAJOR_VERSION < 5 || ENGINE_MINOR_VERSION >= 4
				View->HiddenPrimitives.Add(PrimitiveComponent->GetPrimitiveSceneId());
#else
				View->HiddenPrimitives.Add(PrimitiveComponent->ComponentId);
#endif
			}
		}

		for (auto It = SceneCaptureComponent->HiddenActors.CreateConstIterator(); It; ++It)
		{
			AActor* Actor = *It;

			if (Actor)
			{
				for (UActorComponent* Component : Actor->GetComponents())
				{
					if (UPrimitiveComponent* PrimComp = Cast<UPrimitiveComponent>(Component))
					{
#if ENGINE_MAJOR_VERSION < 5 || ENGINE_MINOR_VERSION >= 4
						View->HiddenPrimitives.Add(PrimComp->GetPrimitiveSceneId());
#else
						View->HiddenPrimitives.Add(PrimComp->ComponentId);
#endif
					}
				}
			}
		}

		if (SceneCaptureComponent->PrimitiveRenderMode == ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList)
		{
			View->ShowOnlyPrimitives.Emplace();

			for (auto It = SceneCaptureComponent->ShowOnlyComponents.CreateConstIterator(); It; ++It)
			{
				// If the primitive component was destroyed, the weak pointer will return NULL.
				UPrimitiveComponent* PrimitiveComponent = It->Get();
				if (PrimitiveComponent)
				{
#if ENGINE_MAJOR_VERSION < 5 || ENGINE_MINOR_VERSION >= 4
					View->HiddenPrimitives.Add(PrimitiveComponent->GetPrimitiveSceneId());
#else
					View->HiddenPrimitives.Add(PrimitiveComponent->ComponentId);
#endif
				}
			}

			for (auto It = SceneCaptureComponent->ShowOnlyActors.CreateConstIterator(); It; ++It)
			{
				AActor* Actor = *It;

				if (Actor)
				{
					for (UActorComponent* Component : Actor->GetComponents())
					{
						if (UPrimitiveComponent* PrimComp = Cast<UPrimitiveComponent>(Component))
						{
#if ENGINE_MAJOR_VERSION < 5 || ENGINE_MINOR_VERSION >= 4
							View->HiddenPrimitives.Add(PrimComp->GetPrimitiveSceneId());
#else
							View->HiddenPrimitives.Add(PrimComp->ComponentId);
#endif
						}
					}
				}
			}
		}
		else if (SceneCaptureComponent->ShowOnlyComponents.Num() > 0 || SceneCaptureComponent->ShowOnlyActors.Num() > 0)
		{
			static bool bWarned = false;

			if (!bWarned)
			{
				UE_LOG(LogTemp, Log, TEXT("Scene Capture has ShowOnlyComponents or ShowOnlyActors ignored by the PrimitiveRenderMode setting! %s"), *SceneCaptureComponent->GetPathName());
				bWarned = true;
			}
		}

		ViewFamily.Views.Add(View);

		View->StartFinalPostprocessSettings(SceneCaptureViewInfo.ViewLocation);
		View->OverridePostProcessSettings(*PostProcessSettings, PostProcessBlendWeight);
		View->EndFinalPostprocessSettings(ViewInitOptions);

		// Include local volumes and camera overrides. The first incompatible view
		// rejects the entire quilt, so don't build the rest of this family.
		if (!ViewStateIndices.IsEmpty() && !SupportsLiveView(*View))
		{
			return false;
		}
	}
	return true;
}

static bool CreateSceneRendererForSceneCapture(
	FSceneInterface* Scene,
	USceneCaptureComponent2D* SceneCaptureComponent,
	FRenderTarget* RenderTarget,
	float MaxViewDistance,
	bool bCaptureSceneColor,
	FPostProcessSettings* PostProcessSettings,
	float PostProcessBlendWeight,
	const AActor* ViewActor,
	TConstArrayView<FSceneCaptureViewInfo> Views,
	TConstArrayView<int32> ViewStateIndices
)
{
	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
		RenderTarget,
		Scene,
		SceneCaptureComponent->ShowFlags)
		.SetResolveScene(!bCaptureSceneColor)
		.SetRealtimeUpdate(SceneCaptureComponent->bCaptureEveryFrame || SceneCaptureComponent->bAlwaysPersistRenderingState));

	if (!SetupLookingGlassViewFamily(
		ViewFamily,
		SceneCaptureComponent,
		Views,
		MaxViewDistance,
		bCaptureSceneColor,
		/* bIsPlanarReflection = */ false,
		PostProcessSettings,
		PostProcessBlendWeight,
		ViewActor,
		ViewStateIndices))
	{
		return false;
	}

	// Screen percentage is still not supported in scene capture.
	ViewFamily.EngineShowFlags.ScreenPercentage = false;
	ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(
		ViewFamily, /* GlobalResolutionFraction = */ 1.0f, /* AllowPostProcessSettingsScreenPercentage = */ false));

	ViewFamily.SceneCaptureSource = SceneCaptureComponent->CaptureSource;
	ViewFamily.SceneCaptureCompositeMode = SceneCaptureComponent->CompositeMode;

	// Reset scene capture's camera cut.
	SceneCaptureComponent->bCameraCutThisFrame = false;

	auto FeatureLevel = ViewFamily.GetFeatureLevel();

	// The live scratch target has only one mip. Skip the legacy mip pass for these batches.
	if (UTextureRenderTarget2D* TextureRenderTarget = SceneCaptureComponent->TextureTarget;
		ViewStateIndices.IsEmpty() && TextureRenderTarget)
	{
		const bool bGenerateMips = TextureRenderTarget->bAutoGenerateMips;
		FGenerateMipsParams GenerateMipsParams{ TextureRenderTarget->MipsSamplerFilter == TF_Nearest ? SF_Point : (TextureRenderTarget->MipsSamplerFilter == TF_Trilinear ? SF_Trilinear : SF_Bilinear),
			TextureRenderTarget->MipsAddressU == TA_Wrap ? AM_Wrap : (TextureRenderTarget->MipsAddressU == TA_Mirror ? AM_Mirror : AM_Clamp),
			TextureRenderTarget->MipsAddressV == TA_Wrap ? AM_Wrap : (TextureRenderTarget->MipsAddressV == TA_Mirror ? AM_Mirror : AM_Clamp) };

		FTextureRenderTargetResource* TextureRenderTargetResource = TextureRenderTarget->GameThread_GetRenderTargetResource();

		ENQUEUE_RENDER_COMMAND(GenerateMips)(
			[TextureRenderTargetResource, bGenerateMips, GenerateMipsParams, FeatureLevel](FRHICommandListImmediate& RHICmdList)
		{
			if (bGenerateMips)
			{
#if (ENGINE_MAJOR_VERSION == 4) && (ENGINE_MINOR_VERSION < 26)
				FGenerateMips::Execute(RHICmdList, TextureRenderTargetResource->GetRenderTargetTexture(), GenerateMipsParams);
#else
				// Just embedded the older version of FGenerateMips::Execute, which became deprecated in 4.26 and removed in 5.1
				TRefCountPtr<IPooledRenderTarget> PooledRenderTarget = CreateRenderTarget(TextureRenderTargetResource->GetRenderTargetTexture(), TEXT("MipGeneration"));
				FRDGBuilder GraphBuilder(RHICmdList);
				//FGenerateMips::Execute(GraphBuilder, GraphBuilder.RegisterExternalTexture(PooledRenderTarget), GenerateMipsParams);
				GraphBuilder.Execute();
#endif
			}
		}
		);
	}

	FGameTime GameTime = FGameTime::CreateUndilated(FApp::GetCurrentTime() - GStartTime, FApp::GetDeltaTime());

	FCanvas Canvas(RenderTarget, nullptr, GameTime, Scene->GetFeatureLevel());
	GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
	return true;
}

void ULookingGlassSceneCaptureComponent2D::UpdateLookingGlassSceneCaptureContents(USceneCaptureComponent2D* CaptureComponent, FLookingGlassRenderingConfig& RenderingConfig, FSceneInterface* Scene)
{
	UpdateLookingGlassSceneCaptureContents(CaptureComponent, RenderingConfig.GetViewInfoArr(), Scene, {});
}

bool ULookingGlassSceneCaptureComponent2D::UpdateLookingGlassSceneCaptureContents(USceneCaptureComponent2D* CaptureComponent,
	TConstArrayView<FSceneCaptureViewInfo> Views, FSceneInterface* Scene, TConstArrayView<int32> ViewStateIndices)
{
	check(CaptureComponent);

	if (UTextureRenderTarget2D* TextureRenderTarget = CaptureComponent->TextureTarget)
	{
		const bool bUseSceneColorTexture = CaptureComponent->CaptureSource != SCS_FinalColorLDR &&
			CaptureComponent->CaptureSource != SCS_FinalColorHDR;

		return CreateSceneRendererForSceneCapture(
			Scene,
			CaptureComponent,
			TextureRenderTarget->GameThread_GetRenderTargetResource(),
			CaptureComponent->MaxViewDistanceOverride,
			bUseSceneColorTexture,
			&CaptureComponent->PostProcessSettings,
			CaptureComponent->PostProcessBlendWeight,
			CaptureComponent->GetViewOwner(),
			Views,
			ViewStateIndices
		);
	}
	return false;
}

void ULookingGlassSceneCaptureComponent2D::ReleaseLiveViewStates()
{
	constexpr int32 FirstLiveState = FLookingGlassRenderingConfig::MaxView;
	if (ViewStates.Num() > FirstLiveState)
	{
		for (int32 Index = FirstLiveState; Index < ViewStates.Num(); ++Index)
		{
			ViewStates[Index].Destroy();
		}
		ViewStates.RemoveAt(FirstLiveState, ViewStates.Num() - FirstLiveState);
	}
}
