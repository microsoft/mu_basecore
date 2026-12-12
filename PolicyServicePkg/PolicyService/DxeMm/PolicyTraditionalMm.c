/** @file
  Implements the Traditional MM policy protocol, providing services to publish and
  access system policy.

  Copyright (c) Microsoft Corporation
  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Uefi.h>
#include "PolicyCommon.h"

/**
  Common Entry of the MM policy service module.

  @param[in] HobList                    HOB list to ingest, or NULL for the default.

  @retval Status                        From internal routine or boot object, should not fail
**/
EFI_STATUS
EFIAPI
PolicyMmCommonEntry (
  IN CONST VOID  *HobList OPTIONAL
  );

/**
  Copy policy HOBs into SMRAM before they are retained by the policy store.

  @param[out] HobList             Receives the copied, terminated HOB list.

  @retval EFI_SUCCESS             The policy HOBs were copied.
  @retval EFI_COMPROMISED_DATA    A policy HOB is malformed.
  @retval EFI_OUT_OF_RESOURCES    The copy could not be allocated.
**/
static
EFI_STATUS
CopyPolicyHobs (
  OUT VOID  **HobList
  )
{
  EFI_HOB_GUID_TYPE       *GuidHob;
  EFI_HOB_GUID_TYPE       *Copy;
  EFI_HOB_GENERIC_HEADER  *End;
  POLICY_HOB_HEADER       *PolicyHob;
  UINT8                   *Buffer;
  UINTN                   Size;
  UINTN                   Offset;
  UINT16                  HobLength;

  Size = 0;
  // Measure only policy HOBs, reserving room for the end marker in one allocation.
  for (GuidHob = GetFirstGuidHob (&gPolicyHobGuid);
       GuidHob != NULL;
       GuidHob = GetNextGuidHob (&gPolicyHobGuid, (UINT8 *)GuidHob + HobLength))
  {
    HobLength = GET_HOB_LENGTH (GuidHob);
    if ((HobLength < sizeof (EFI_HOB_GUID_TYPE) + sizeof (POLICY_HOB_HEADER)) ||
        ((HobLength & 7) != 0) ||
        (Size > MAX_UINTN - HobLength - sizeof (EFI_HOB_GENERIC_HEADER)))
    {
      return EFI_COMPROMISED_DATA;
    }

    Size += HobLength;
  }

  Buffer = AllocateZeroPool (Size + sizeof (EFI_HOB_GENERIC_HEADER));
  if (Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  // Copy policy HOBs into the measured allocation, checking remaining capacity.
  Offset = 0;
  for (GuidHob = GetFirstGuidHob (&gPolicyHobGuid);
       GuidHob != NULL;
       GuidHob = GetNextGuidHob (&gPolicyHobGuid, (UINT8 *)GuidHob + HobLength))
  {
    HobLength = GET_HOB_LENGTH (GuidHob);
    if (HobLength > Size - Offset) {
      goto Error;
    }

    Copy = (EFI_HOB_GUID_TYPE *)(Buffer + Offset);
    CopyMem (Copy, GuidHob, HobLength);
    // Validate the copied policy HOB before ingestion.
    PolicyHob = (POLICY_HOB_HEADER *)GET_GUID_HOB_DATA (Copy);
    if (!PolicyHob->Removed && !(PolicyHob->Attributes & POLICY_ATTRIBUTE_PEI_ONLY) &&
        ((PolicyHob->PolicySize == 0) ||
         (PolicyHob->PolicySize > PolicyHob->AllocationSize) ||
         (PolicyHob->AllocationSize > HobLength - sizeof (*Copy) - sizeof (*PolicyHob))))
    {
      goto Error;
    }

    Offset += HobLength;
  }

  End            = (EFI_HOB_GENERIC_HEADER *)(Buffer + Offset);
  End->HobType   = EFI_HOB_TYPE_END_OF_HOB_LIST;
  End->HobLength = sizeof (*End);
  *HobList       = Buffer;
  return EFI_SUCCESS;

Error:
  FreePool (Buffer);
  return EFI_COMPROMISED_DATA;
}

/**
  Entry to the Traditional MM policy service module.

  @param[in] ImageHandle                The image handle.
  @param[in] SystemTable                The system table.

  @retval Status                        From internal routine or boot object, should not fail
**/
EFI_STATUS
EFIAPI
PolicyTraditionalMmEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  VOID        *HobList;

  Status = CopyPolicyHobs (&HobList);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to copy policy HOBs: %r\n", __func__, Status));
    return Status;
  }

  // Retain the snapshot even on failure because ingestion may have retained pointers.
  return PolicyMmCommonEntry (HobList);
}
