#include "TtdGameWorldActor.h"

#include "Engine/World.h"
#include "TtdPlayerController.h"

bool ATtdGameWorldActor::CanPlaceNativeMapSign() const
{
    return bNativeOpenTTDViewActive && NativeOpenTTDClient && NativeOpenTTDClient->IsConnected() &&
        NativeMapGeneration != 0 && (NativeOpenTTDSnapshot.NativeGameMode == 2 ||
            (NativeOpenTTDSnapshot.NativeGameMode == 1 && NativeOpenTTDSnapshot.bCompanyValid));
}

bool ATtdGameWorldActor::SubmitNativeMapSignAction(TFunction<bool()>&& Submit, const FString& Failure)
{
    const uint64 Token = NativeMapSignRequest.Begin();
    const auto Discard = [this, Token]() { NativeMapSignRequest.DiscardQueued(Token); };
    const bool bAccepted = SubmitOrQueueNativeAction([this, Token, Submit = MoveTemp(Submit)]()
    {
        if (!NativeMapSignRequest.IsCurrent(Token) || !Submit()) return false;
        NativeMapSignRequest.MarkSubmitted(Token, NativeOpenTTDClient->GetOutstandingSequence());
        return true;
    }, FString(), Failure, UINT32_MAX, Discard);
    if (!bAccepted) Discard();
    return bAccepted;
}

bool ATtdGameWorldActor::RequestPlaceNativeMapSign(ttd3d::sim::TileCoord Tile)
{
    if (!CanPlaceNativeMapSign() || NativeMapSignRequest.IsPending() || Tile.x < 0 || Tile.y < 0 ||
        static_cast<uint32>(Tile.x) >= NativeMapWidth || static_cast<uint32>(Tile.y) >= NativeMapHeight) return false;

    const uint32 Generation = NativeMapGeneration;
    return SubmitNativeMapSignAction([this, Tile, Generation]()
    {
        return Generation == NativeMapGeneration && CanPlaceNativeMapSign() &&
            NativeOpenTTDClient->RequestPlaceMapSign(Tile.x, Tile.y, Generation);
    }, TEXT("OpenTTD could not submit the sign placement."));
}

bool ATtdGameWorldActor::RequestRenameNativeMapSign(uint32 SignId, uint32 Revision, const FString& Name, uint8 Colour)
{
    if (!CanPlaceNativeMapSign() || NativeMapSignRequest.IsPending()) return false;
    if (Revision == 0 || Revision != LatestNativeMapSignRevision)
    {
        SetToast(TEXT("The sign list changed. Reopen the sign before making changes."));
        return false;
    }
    const auto* Sign = NativeMapSigns.FindByPredicate([SignId](const auto& Item) { return Item.id == SignId; });
    if (!Sign || (Sign->flags & Ttd3dBridge::MAP_SIGN_EDITABLE) == 0) return false;
    if (FTCHARToUTF8(*Name).Length() >= static_cast<int32>(Ttd3dBridge::MAX_MAP_SIGN_NAME_BYTES))
    {
        SetToast(TEXT("Enter no more than 31 characters for the sign."));
        return false;
    }

    const uint32 Generation = NativeMapGeneration;
    return SubmitNativeMapSignAction([this, SignId, Name, Colour, Revision, Generation]()
    {
        return Generation == NativeMapGeneration && Revision == LatestNativeMapSignRevision &&
            CanPlaceNativeMapSign() && NativeOpenTTDClient->RequestRenameMapSign(SignId, Name, Colour, Revision, Generation);
    }, TEXT("The sign could not be edited. Reopen it and try again."));
}

void ATtdGameWorldActor::ResetNativeMapSigns()
{
    NativeMapSigns.Reset();
    NewNativeMapSigns.Reset();
    NativeMapSignRevision = 0;
    LatestNativeMapSignRevision = 0;
    NativeMapSignReadRevision = 0;
    NativeMapSignCursor = 0;
    PendingOpenNativeMapSignId = Ttd3dBridge::MAP_SIGN_NONE;
    NativeMapSignRequest.Reset();

    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        PC->CloseNativeMapSignEditor();
        PC->bShowNativeMapSignList = false;
    }
}

void ATtdGameWorldActor::ConsumeNativeMapSigns()
{
    FTtdOpenTTDMapSignPage Page;
    if (!NativeOpenTTDClient->TryConsumeMapSignPage(Page)) return;

    const bool bCurrentMap = Page.MapGeneration == NativeMapGeneration && NativeMapGeneration != 0;
    LatestNativeMapSignRevision = bCurrentMap ? Page.Revision : 0;
    if (!Page.bValid || !bCurrentMap || (NativeMapSignCursor != 0 && Page.Revision != NativeMapSignReadRevision))
    {
        NewNativeMapSigns.Reset();
        NativeMapSignCursor = 0;
        NativeMapSignReadRevision = 0;
        return;
    }

    if (NativeMapSignCursor == 0) NewNativeMapSigns.Reset();
    NewNativeMapSigns.Append(MoveTemp(Page.Records));
    if (Page.NextCursor != Ttd3dBridge::MAP_SIGN_NONE)
    {
        NativeMapSignCursor = Page.NextCursor;
        NativeMapSignReadRevision = Page.Revision;
        return;
    }

    NativeMapSigns = MoveTemp(NewNativeMapSigns);
    NativeMapSignRevision = Page.Revision;
    NativeMapSignCursor = 0;
    NativeMapSignReadRevision = 0;

    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        const uint32 OpenId = PC->OpenNativeMapSignId;
        if (OpenId != Ttd3dBridge::MAP_SIGN_NONE &&
            !NativeMapSigns.ContainsByPredicate([OpenId](const auto& Sign) { return Sign.id == OpenId; }))
            PC->CloseNativeMapSignEditor();
        if (PendingOpenNativeMapSignId != Ttd3dBridge::MAP_SIGN_NONE)
            PC->OpenNativeMapSignEditor(PendingOpenNativeMapSignId);
    }
    PendingOpenNativeMapSignId = Ttd3dBridge::MAP_SIGN_NONE;
}

void ATtdGameWorldActor::CompleteNativeMapSignCommand(const FTtdOpenTTDCommandResult& Result)
{
    if (!NativeMapSignRequest.Complete(Result.Sequence) || Result.MapGeneration != NativeMapGeneration) return;
    LatestNativeMapSignRevision = Result.MapSignRevision;
    if (!Result.bSucceeded)
    {
        SetNativeErrorToast(Result.ErrorMessage.IsEmpty()
            ? TEXT("OpenTTD rejected the sign request. Check the map, permissions, and 31-character limit.")
            : Result.ErrorMessage);
        return;
    }

    if (Result.Kind == Ttd3dBridge::RequestKind::PlaceMapSign)
    {
        PendingOpenNativeMapSignId = Result.TargetEntityId;
        SetToast(TEXT("OpenTTD placed the sign."));
        return;
    }
    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        if (PC->OpenNativeMapSignId == Result.TargetEntityId) PC->CloseNativeMapSignEditor();
    }
    SetToast(TEXT("OpenTTD updated the sign list."));
}
