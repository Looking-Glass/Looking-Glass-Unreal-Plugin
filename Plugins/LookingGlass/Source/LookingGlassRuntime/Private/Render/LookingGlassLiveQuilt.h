#pragma once

#include "Render/LookingGlassRenderingConfig.h"

namespace LookingGlass::Live
{
/** An aligned set of view rectangles, reused for each batch of a live quilt. */
struct FLayout
{
	static constexpr int32 MaxViews = FLookingGlassRenderingConfig::MaxView;
	// UE uses an eight-bit visibility mask for dynamic primitives.
	static_assert(MaxViews <= 8);

	FLayout(const FLookingGlassTilingQuality& Tiling, int32 MaxTextureSize)
		: Views(Tiling.GetNumTiles())
		, Columns(Tiling.TilesX)
		, QuiltHeight(Tiling.QuiltH)
		, Tile(Tiling.TileSizeX, Tiling.TileSizeY)
		// UE quantizes view origins to multiples of eight when building the scene textures.
		, Pitch(Align(Tile.X, 8))
		, Slots(Pitch > 0 ? FMath::Min3(Views, MaxViews, MaxTextureSize / Pitch) : 0)
		, TargetSize(Pitch * Slots, Tile.Y)
	{
		for (int32 Slot = 0; Slot < Slots; ++Slot)
		{
			Origins[Slot] = FIntPoint(Slot * Pitch, 0);
		}
	}

	void ArrangeForMotionBlur();

	int32 BatchSize(int32 Batch) const
	{
		return FMath::Clamp(Views - Batch * Slots, 0, Slots);
	}

	// Split the sweep into contiguous runs, one per temporal history. Render one
	// view from each run per batch. Only the first Views % Slots runs have an extra view.
	int32 ViewIndex(int32 Batch, int32 Slot) const
	{
		return Slot * (Views / Slots) + FMath::Min(Slot, Views % Slots) + Batch;
	}

	FIntRect SourceRect(int32 Slot) const
	{
		return FIntRect(Origins[Slot], Origins[Slot] + Tile);
	}

	FIntPoint Destination(int32 View) const
	{
		return FIntPoint((View % Columns) * Tile.X, QuiltHeight - (1 + View / Columns) * Tile.Y);
	}

	int32 HistoryIndex(int32 Rotation, int32 Slot) const
	{
		// The native and 2D capture paths own indices 0..MaxViews-1.
		return MaxViews + (Rotation + Slot) % Slots;
	}

	int32 NextRotation(int32 Rotation) const
	{
		// The next run follows the last view of its left neighbor. This also
		// makes the first view of the next quilt follow the final view of this one.
		return (Rotation + Slots - 1) % Slots;
	}

	const int32 Views;
	const int32 Columns;
	const int32 QuiltHeight;
	const FIntPoint Tile;
	const int32 Pitch;
	const int32 Slots;
	FIntPoint TargetSize;

private:
	FIntPoint Origins[MaxViews];
};
}
