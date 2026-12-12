/** @file
  Implements the Standalone MM policy protocol, providing services to publish and
  access system policy.

  Copyright (c) Microsoft Corporation
  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Uefi.h>
#include <Library/MmServicesTableLib.h>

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
  Entry to the Standalone MM policy service module.

  @param[in] ImageHandle                The image handle.
  @param[in] SystemTable                The system table.

  @retval Status                        From internal routine or boot object, should not fail
**/
EFI_STATUS
EFIAPI
PolicyStandaloneMmEntry (
  IN EFI_HANDLE           ImageHandle,
  IN EFI_MM_SYSTEM_TABLE  *SystemTable
  )
{
  return PolicyMmCommonEntry (NULL);
}
