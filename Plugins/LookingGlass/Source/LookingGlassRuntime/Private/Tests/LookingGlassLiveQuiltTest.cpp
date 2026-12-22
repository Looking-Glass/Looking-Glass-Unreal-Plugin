#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Render/LookingGlassLiveQuilt.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLookingGlassLiveQuiltTest,
	"LookingGlass.Rendering.LiveQuiltLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLookingGlassLiveQuiltTest::RunTest(const FString& Parameters)
{
	using LookingGlass::Live::FLayout;

	const FLayout Go(FLookingGlassTilingQuality(TEXT("Go"), 11, 6, 4092, 4092, 0.5625f), 16384);
	TestEqual(TEXT("Go keeps all camera angles"), Go.Views, 66);
	TestEqual(TEXT("Go source stride"), Go.Pitch, 376);
	TestEqual(TEXT("Go last batch size"), Go.BatchSize(8), 2);
	TestEqual(TEXT("Go view 0 is bottom left"), Go.Destination(0), FIntPoint(0, 3410));
	TestEqual(TEXT("Go view 65 is top right"), Go.Destination(65), FIntPoint(3720, 0));
	FLayout GoBlur = Go;
	GoBlur.ArrangeForMotionBlur();
	TestEqual(TEXT("Go keeps eight slots with motion blur"), GoBlur.Slots, 8);

	FLayout ShortBlur(FLookingGlassTilingQuality(TEXT("Custom"), 5, 3, 1048, 628, 1.0f), 16384);
	ShortBlur.ArrangeForMotionBlur();
	TestEqual(TEXT("Short motion-blur sweeps use two histories"), ShortBlur.Slots, 2);
	TestTrue(TEXT("Short motion-blur sweeps stack the views vertically"),
		ShortBlur.SourceRect(1).Min.Y >= ShortBlur.SourceRect(0).Max.Y);
	TestEqual(TEXT("Odd short sweep finishes with one tile"), ShortBlur.BatchSize(7), 1);
	TestEqual(TEXT("Second run primes from the final angle of the first"), ShortBlur.ViewIndex(-1, 1), 7);

	const FLayout Padded(FLookingGlassTilingQuality(TEXT("4K"), 5, 9, 4096, 4096, 1.77778f), 16384);
	TestEqual(TEXT("4K preserves the unused top row and right column"), Padded.Destination(44), FIntPoint(3276, 1));
	TestEqual(TEXT("4K tile width excludes alignment padding"), Padded.SourceRect(2).Width(), 819);
	const FLayout Wide(FLookingGlassTilingQuality(TEXT("Wide"), 2, 8, 8192, 4096, 1.0f), 16384);
	TestEqual(TEXT("A batch fits the hardware texture limit"), Wide.Slots, 4);

	// Exercise every custom grid size supported by the editor, including partial
	// batches and targets where the texture width limits the number of slots.
	for (int32 X = 1; X <= 16; ++X)
	{
		for (int32 Y = 1; Y <= 16; ++Y)
		{
			const FLookingGlassTilingQuality Tiling(TEXT("Custom"), X, Y, 8191, 4093, 1.0f);
			const FLayout Layout(Tiling, 16384);
			FLayout Blur = Layout;
			Blur.ArrangeForMotionBlur();
			const FIntRect Bounds(FIntPoint::ZeroValue, Blur.TargetSize);
			for (int32 Slot = 0; Slot < Blur.Slots; ++Slot)
			{
				const FIntRect Rect = Blur.SourceRect(Slot);
				if (Rect.Size() != Blur.Tile || Rect.Min.X % 8 || Rect.Min.Y % 8
					|| !Bounds.Contains(Rect.Min) || !Bounds.Contains(Rect.Max - FIntPoint(1, 1))
					|| (Slot > 0 && (Blur.ViewIndex(-1, Slot) < 0 || Blur.ViewIndex(-1, Slot) != Blur.ViewIndex(0, Slot) - 1)))
				{
					AddError(FString::Printf(TEXT("Invalid motion blur layout at %dx%d slot %d"), X, Y, Slot));
					return false;
				}
				for (int32 Other = 0; Other < Slot; ++Other)
				{
					if (Rect.Intersect(Blur.SourceRect(Other)))
					{
						AddError(FString::Printf(TEXT("Overlapping motion blur tiles at %dx%d"), X, Y));
						return false;
					}
				}
			}

			TArray<int32> LastView;
			LastView.Init(INDEX_NONE, FLayout::MaxViews);
			int32 Rotation = 0;
			for (int32 Frame = 0; Frame <= Layout.Slots; ++Frame)
			{
				TBitArray<> Seen(false, Layout.Views);
				for (int32 Batch = 0; Layout.BatchSize(Batch) > 0; ++Batch)
				{
					uint32 UsedSlots = 0;
					for (int32 Slot = 0; Slot < Layout.BatchSize(Batch); ++Slot)
					{
						const int32 View = Layout.ViewIndex(Batch, Slot);
						const int32 History = Layout.HistoryIndex(Rotation, Slot) - FLayout::MaxViews;
						const FIntRect Rect = Layout.SourceRect(Slot);
						// Match CopyToQuiltShader_RenderThread, including unused rows at the top.
						const FIntPoint NativeDestination((View % X) * Tiling.TileSizeX,
							((Layout.Views - View - 1) / X) * Tiling.TileSizeY + Tiling.QuiltH - Y * Tiling.TileSizeY);
						if (!Seen.IsValidIndex(View) || Seen[View] || !LastView.IsValidIndex(History)
							|| Layout.Destination(View) != NativeDestination
							|| (UsedSlots & (1u << History)) || Rect.Min.X % 8 != 0 || Rect.Max.X > 16384
							|| (LastView[History] != INDEX_NONE && (LastView[History] + 1) % Layout.Views != View))
						{
							AddError(FString::Printf(TEXT("Invalid %dx%d quilt at frame %d batch %d slot %d (view %d, history %d)"),
								X, Y, Frame, Batch, Slot, View, History));
							return false;
						}
						Seen[View] = true;
						LastView[History] = View;
						UsedSlots |= 1u << History;
					}
				}
				if (Seen.CountSetBits() != Layout.Views)
				{
					AddError(FString::Printf(TEXT("%dx%d quilt omitted a view"), X, Y));
					return false;
				}
				Rotation = Layout.NextRotation(Rotation);
			}
		}
	}
	return true;
}

#endif
