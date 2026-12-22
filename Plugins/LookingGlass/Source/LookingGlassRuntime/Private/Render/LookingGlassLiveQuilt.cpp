#include "Render/LookingGlassLiveQuilt.h"
#include "Game/LookingGlassCameraComponent.h"
#include "Game/LookingGlassSceneCaptureComponent2D.h"
#include "Misc/LookingGlassLog.h"
#include "Misc/LookingGlassStats.h"
#include "DynamicRHI.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "TextureResource.h"

namespace LookingGlass::Live
{
static TAutoConsoleVariable<int32> CVarLiveQuilt(
	TEXT("LookingGlass.LiveQuilt"), 0,
	TEXT("1 renders all live quilt views in aligned batches on DirectX 12. 0 restores regular capture. ")
	TEXT("Lumen, screen-space GI, global ray-traced shadows and adaptive exposure use the regular capture layout."));

// MotionBlurApply.usf samples with the absolute scene texture pixel. Use a
// small amount of padding to keep that sample pattern close to the one at
// (0,0) used by regular single-view capture. See RandomInterleavedGradientNoise.ush.
static double MotionBlurNoiseError(int32 X, int32 Y)
{
	const double Phase = X * 0.06711056 + Y * 0.00583715;
	const double Offset = Phase - FMath::FloorToDouble(Phase);
	auto Variance = [](double Shift)
	{
		const double Noise = Shift * 52.9829189;
		const double Fraction = Noise - FMath::FloorToDouble(Noise);
		return Fraction * (1.0 - Fraction);
	};
	// The inner fractional part wraps for a fraction Offset of the pixels.
	return (1.0 - Offset) * Variance(Offset) + Offset * Variance(Offset - 1.0);
}

void FLayout::ArrangeForMotionBlur()
{
	// Short sweeps have large jumps between angles and only one or two
	// samples per history at full batch width. Use longer runs and stack
	// their tiles vertically to keep blur sampling close to the original.
	const bool bShortSweep = Views <= 2 * MaxViews;
	if (bShortSweep)
	{
		Slots = FMath::Min(Slots, 2);
	}
	const int32 BatchColumns = bShortSweep ? 1 : 4;

	// Bound the search to 13 x 9 aligned locations per tile.
	constexpr int32 PadX = 96, PadY = 64;
	const FIntPoint Cell(Pitch + PadX, Align(Tile.Y, 8) + PadY);
	TargetSize = FIntPoint::ZeroValue;
	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		const FIntPoint Base((Slot % BatchColumns) * Cell.X, (Slot / BatchColumns) * Cell.Y);
		double Best = 1.0;
		for (int32 Y = Base.Y; Y <= Base.Y + PadY; Y += 8)
		{
			for (int32 X = Base.X; X <= Base.X + PadX; X += 8)
			{
				const double Error = MotionBlurNoiseError(X, Y);
				if (Error < Best)
				{
					Best = Error;
					Origins[Slot] = FIntPoint(X, Y);
				}
			}
		}
		TargetSize = TargetSize.ComponentMax(Origins[Slot] + FIntPoint(Pitch, Tile.Y));
	}
}

using FCopies = TArray<FRHICopyTextureInfo, TInlineAllocator<FLayout::MaxViews>>;

static void CopyBatch(FTextureRenderTargetResource* Batch, FTextureRenderTargetResource* Quilt, FCopies&& Copies)
{
	// This command follows the scene render and precedes the next use of the same
	// scratch target. All transfers stay on the GPU at the Bridge's native precision.
	ENQUEUE_RENDER_COMMAND(LookingGlassCopyLiveBatch)(
		[Batch, Quilt, Copies = MoveTemp(Copies)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* Source = Batch->GetRenderTargetTexture();
		FRHITexture* Destination = Quilt->GetRenderTargetTexture();
		RHICmdList.Transition({
			FRHITransitionInfo(Source, ERHIAccess::Unknown, ERHIAccess::CopySrc),
			FRHITransitionInfo(Destination, ERHIAccess::Unknown, ERHIAccess::CopyDest)
		});
		for (const auto& Copy : Copies)
		{
			RHICmdList.CopyTexture(Source, Destination, Copy);
		}
		RHICmdList.Transition({
			FRHITransitionInfo(Source, ERHIAccess::CopySrc, ERHIAccess::SRVMask),
			FRHITransitionInfo(Destination, ERHIAccess::CopyDest, ERHIAccess::SRVMask)
		});
	});
}
} // namespace LookingGlass::Live

bool ULookingGlassCameraComponent::SupportsLiveQuilt()
{
	return GDynamicRHI && RHIGetInterfaceType() == ERHIInterfaceType::D3D12
		&& GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM6 && !IsForwardShadingEnabled(GMaxRHIShaderPlatform);
}

bool ULookingGlassCameraComponent::TryRenderLiveQuilt(UTextureRenderTarget2D* Quilt)
{
	using namespace LookingGlass::Live;
	if (CVarLiveQuilt.GetValueOnGameThread() == 0)
	{
		if (LiveBatchTarget && CaptureDriver)
		{
			CaptureDriver->ReleaseLiveViewStates();
		}
		LiveBatchTarget = nullptr;
		return false;
	}

	UWorld* World = GetWorld();
	if (!Quilt || OverrideQuiltTexture2D || !SupportsLiveQuilt()
		|| !World || !World->Scene || !IsVisible() || World->GetFeatureLevel() < ERHIFeatureLevel::SM6
		|| Quilt->GetFormat() != PF_A2B10G10R10 || Quilt->SizeX != TilingValues.QuiltW || Quilt->SizeY != TilingValues.QuiltH)
	{
		return false;
	}

	FLayout Layout(TilingValues, GMaxTextureDimensions);
	if (Layout.Slots < 2 || Layout.Tile.X <= 0 || Layout.Tile.Y <= 0 || Layout.Columns <= 0 || TilingValues.TilesY <= 0
		|| Layout.Tile.X != Quilt->SizeX / Layout.Columns || Layout.Tile.Y != Quilt->SizeY / TilingValues.TilesY)
	{
		return false;
	}

	if (bEnableMotionBlur)
	{
		Layout.ArrangeForMotionBlur();
		if (Layout.TargetSize.GetMax() > static_cast<int32>(GMaxTextureDimensions))
		{
			return false;
		}
	}

	SetupCaptureDriver();
	if (!CaptureDriver || CaptureDriver->CaptureSource != SCS_FinalColorLDR)
	{
		return false;
	}
	// The shadow denoiser does not reproduce single-view history across the batch.
	// Check the project switch separately from ray tracing support (also needed by MRQ).
	static const auto* RayTracedShadows = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Shadows"));
	if (RayTracedShadows && RayTracedShadows->GetInt() != 0 && CaptureDriver->bUseRayTracingIfEnabled && IsRayTracingEnabled())
	{
		static bool bReportedShadows = false;
		if (!bReportedShadows)
		{
			UE_LOG(LookingGlassLogRender, Display, TEXT("Ray-traced shadows enabled globally. Using regular capture to preserve shadow history."));
			bReportedShadows = true;
		}
		return false;
	}
	RefreshInterpolatedCameraState();
	TextureTarget2DRendering = nullptr;
	SCOPE_CYCLE_COUNTER(STAT_CaptureScene_GameThread);

	const FIntPoint SizeXY = Layout.TargetSize;
	if (!LiveBatchTarget || LiveBatchTarget->SizeX != SizeXY.X || LiveBatchTarget->SizeY != SizeXY.Y)
	{
		LiveBatchTarget = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient | RF_TextExportTransient);
		LiveBatchTarget->InitCustomFormat(SizeXY.X, SizeXY.Y, PF_A2B10G10R10, false);
		LiveBatchTarget->UpdateResourceImmediate();
		LiveHistoryRotation = 0;
	}

	const float Cone = GetDeviceViewCone();
	World->SendAllEndOfFrameUpdates();
	CaptureDriver->TextureTarget = LiveBatchTarget;
	auto* Scratch = LiveBatchTarget->GameThread_GetRenderTargetResource();
	auto* Target = Quilt->GameThread_GetRenderTargetResource();
	// Motion vectors need the preceding angle at this frame's time. Prime
	// every run except the first in one extra draw, without copying its output.
	for (int32 Batch = bEnableMotionBlur ? -1 : 0; Layout.BatchSize(Batch) > 0; ++Batch)
	{
		const bool bPrime = Batch < 0;
		const int32 Count = bPrime ? Layout.Slots - 1 : Layout.BatchSize(Batch);
		TArray<FSceneCaptureViewInfo, TInlineAllocator<FLayout::MaxViews>> Views;
		TArray<int32, TInlineAllocator<FLayout::MaxViews>> History;
		FCopies Copies;
		Views.AddZeroed(Count);
		for (int32 Element = 0; Element < Count; ++Element)
		{
			const int32 Slot = bPrime ? Element + 1 : Element;
			const int32 Index = Layout.ViewIndex(Batch, Slot);
			auto& View = Views[Element];
			View.StereoPass = EStereoscopicPass::eSSP_FULL;
			View.ViewRect = Layout.SourceRect(Slot);
			ComputeViewInfo(Index, Layout.Views, Cone, View.ViewLocation, View.ViewRotationMatrix, View.ProjectionMatrix);
			History.Add(Layout.HistoryIndex(LiveHistoryRotation, Slot));

			if (bPrime)
			{
				continue;
			}

			auto& Copy = Copies.AddDefaulted_GetRef();
			const FIntPoint Destination = Layout.Destination(Index);
			Copy.SourcePosition = FIntVector(View.ViewRect.Min.X, View.ViewRect.Min.Y, 0);
			Copy.DestPosition = FIntVector(Destination.X, Destination.Y, 0);
			Copy.Size = FIntVector(Layout.Tile.X, Layout.Tile.Y, 1);
		}
		if (!ULookingGlassSceneCaptureComponent2D::UpdateLookingGlassSceneCaptureContents(CaptureDriver, Views, World->Scene, History))
		{
			// The regular capture will overwrite every tile, including any earlier batches.
			CaptureDriver->TextureTarget = nullptr;
			return false;
		}
		if (!bPrime)
		{
			CopyBatch(Scratch, Target, MoveTemp(Copies));
		}
	}
	CaptureDriver->TextureTarget = nullptr;
	LiveHistoryRotation = Layout.NextRotation(LiveHistoryRotation);
	bLastQuiltWasLive = true;
	UE_LOG(LookingGlassLogRender, Verbose, TEXT("Live quilt rendered %d views of %dx%d in batches of up to %d."),
		Layout.Views, Layout.Tile.X, Layout.Tile.Y, Layout.Slots);
	return true;
}
