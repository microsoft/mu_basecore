/** @file
  Host based unit tests for the Dxe/MM policy service module.

  Copyright (c) Microsoft Corporation.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent

**/
#include <Uefi.h>
#include <Uefi/UefiMultiPhase.h>
#include <Pi/PiMultiPhase.h>
#include <Library/UefiLib.h>
#include <Library/DebugLib.h>
#include <Library/UnitTestLib.h>
#include <Library/PrintLib.h>
#include <PolicyInterface.h>
#include <PolicyCommon.h>
#include <Library/MmServicesTableLib.h>
#include <Protocol/MmPolicy.h>

#define UNIT_TEST_NAME     "DXE/MM Policy Service Unit Test"
#define UNIT_TEST_VERSION  "1.0"

//
// Reaching into the binary for testing.
//

extern LIST_ENTRY  mPolicyListHead;
extern LIST_ENTRY  mNotifyListHead;
extern BOOLEAN     mNotifyInProgress;
extern BOOLEAN     mCallbacksDeleted;

//
// Internal tracking.
//

typedef struct _NOTIFICATION_TRACKER {
  EFI_GUID    Guid;
  UINT32      Events;
  UINT32      Priority;
} NOTIFICATION_TRACKER;

NOTIFICATION_TRACKER  Notifications[100]      = { 0 };
UINT32                NotificationsCount      =  0;
UINT32                NotifyCountUpdateRemove =  0;

STATIC struct {
  EFI_HOB_GUID_TYPE         GuidHob;
  POLICY_HOB_HEADER         Header;
  UINT8                     Data[8];
  EFI_HOB_GENERIC_HEADER    End;
} mTestPolicyHob;
STATIC BOOLEAN              mTestPolicyHobPresent;
STATIC VOID                 *mCopiedHobList;
STATIC EFI_HOB_GUID_TYPE    *mFirstPolicyHob;
STATIC EFI_MM_SYSTEM_TABLE  mMmst;
EFI_MM_SYSTEM_TABLE         *gMmst = &mMmst;
STATIC UINTN                mInstalledIndicators;
STATIC EFI_GUID             mIndicatorGuids[8];

EFI_STATUS
EFIAPI
PolicyTraditionalMmEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  );

//
// Boiler plate functions required by PolicyCommon
//

VOID *
EFIAPI
GetFirstGuidHob (
  IN CONST EFI_GUID  *Guid
  )
{
  return mTestPolicyHobPresent ? mFirstPolicyHob : NULL;
}

VOID *
EFIAPI
GetNextGuidHob (
  IN CONST EFI_GUID  *Guid,
  IN CONST VOID      *HobStart
  )
{
  EFI_HOB_GUID_TYPE  *Hob;

  Hob = (EFI_HOB_GUID_TYPE *)HobStart;
  if ((Hob->Header.HobType == EFI_HOB_TYPE_GUID_EXTENSION) && CompareGuid (Guid, &Hob->Name)) {
    return Hob;
  }

  return NULL;
}

EFI_STATUS
EFIAPI
TestInstallProtocol (
  IN OUT EFI_HANDLE      *Handle,
  IN EFI_GUID            *Protocol,
  IN EFI_INTERFACE_TYPE  InterfaceType,
  IN VOID                *Interface
  )
{
  POLICY_ENTRY  *Entry;

  *Handle = (EFI_HANDLE)&mMmst;
  if (CompareGuid (Protocol, &gMmPolicyProtocolGuid)) {
    if (!IsListEmpty (&mPolicyListHead)) {
      Entry          = POLICY_ENTRY_FROM_LINK (mPolicyListHead.ForwardLink);
      mCopiedHobList = (UINT8 *)Entry->Policy -
                       sizeof (EFI_HOB_GUID_TYPE) - sizeof (POLICY_HOB_HEADER);
    }
  } else {
    mIndicatorGuids[mInstalledIndicators++] = *Protocol;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
TestUninstallProtocol (
  IN EFI_HANDLE  Handle,
  IN EFI_GUID    *Protocol,
  IN VOID        *Interface
  )
{
  UINTN  Index;

  for (Index = 0; Index < mInstalledIndicators; Index++) {
    if (CompareGuid (Protocol, &mIndicatorGuids[Index])) {
      mIndicatorGuids[Index] = mIndicatorGuids[--mInstalledIndicators];
      return EFI_SUCCESS;
    }
  }

  return EFI_NOT_FOUND;
}

/**
  Cleans up the policy and test state.

  @param[in]  Context                     Unused.
**/
VOID
EFIAPI
PolicyServiceCleanup (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  POLICY_NOTIFY_ENTRY  *NotifyEntry;
  POLICY_ENTRY         *PolicyEntry;

  mNotifyInProgress = FALSE;
  mCallbacksDeleted = FALSE;

  while (!IsListEmpty (&mNotifyListHead)) {
    NotifyEntry = POLICY_NOTIFY_ENTRY_FROM_LINK (mNotifyListHead.ForwardLink);
    RemoveEntryList (&NotifyEntry->Link);
    FreePool (NotifyEntry);
  }

  while (!IsListEmpty (&mPolicyListHead)) {
    PolicyEntry = POLICY_ENTRY_FROM_LINK (mPolicyListHead.ForwardLink);
    RemoveEntryList (&PolicyEntry->Link);
    if (!PolicyEntry->FromHob) {
      FreePool (PolicyEntry->Policy);
    }

    FreePool (PolicyEntry);
  }

  if (mCopiedHobList != NULL) {
    FreePool (mCopiedHobList);
    mCopiedHobList = NULL;
  }

  mTestPolicyHobPresent = FALSE;
  mInstalledIndicators  = 0;
  ZeroMem (&Notifications[0], sizeof (Notifications));
  NotificationsCount      = 0;
  NotifyCountUpdateRemove = 0;
}

STATIC
VOID
InitTestPolicyHob (
  VOID
  )
{
  ZeroMem (&mTestPolicyHob, sizeof (mTestPolicyHob));
  mTestPolicyHob.GuidHob.Header.HobType   = EFI_HOB_TYPE_GUID_EXTENSION;
  mTestPolicyHob.GuidHob.Header.HobLength = sizeof (EFI_HOB_GUID_TYPE) + sizeof (POLICY_HOB_HEADER) + sizeof (mTestPolicyHob.Data);
  mTestPolicyHob.GuidHob.Name             = gPolicyHobGuid;
  mTestPolicyHob.Header.PolicySize        = sizeof (mTestPolicyHob.Data);
  mTestPolicyHob.Header.AllocationSize    = sizeof (mTestPolicyHob.Data);
  mTestPolicyHob.End.HobType              = EFI_HOB_TYPE_END_OF_HOB_LIST;
  mTestPolicyHob.End.HobLength            = sizeof (mTestPolicyHob.End);
  SetMem (mTestPolicyHob.Data, sizeof (mTestPolicyHob.Data), 0x5A);
  mFirstPolicyHob       = &mTestPolicyHob.GuidHob;
  mTestPolicyHobPresent = TRUE;
}

UNIT_TEST_STATUS
EFIAPI
HobPolicyCopyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;
  UINT8       Buffer[sizeof (mTestPolicyHob.Data)];
  UINT8       Expected[sizeof (mTestPolicyHob.Data)];
  UINT16      Size;

  InitTestPolicyHob ();
  Status = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  SetMem (mTestPolicyHob.Data, sizeof (mTestPolicyHob.Data), 0xA5);
  Size   = sizeof (Buffer);
  Status = CommonGetPolicy (&mTestPolicyHob.Header.PolicyGuid, NULL, Buffer, &Size);
  UT_ASSERT_NOT_EFI_ERROR (Status);
  UT_ASSERT_EQUAL (Size, sizeof (Buffer));
  SetMem (Expected, sizeof (Expected), 0x5A);
  UT_ASSERT_MEM_EQUAL (Buffer, Expected, sizeof (Buffer));

  Status = CommonSetPolicy (&mTestPolicyHob.Header.PolicyGuid, 0, mTestPolicyHob.Data, sizeof (mTestPolicyHob.Data));
  UT_ASSERT_NOT_EFI_ERROR (Status);
  Size   = sizeof (Buffer);
  Status = CommonGetPolicy (&mTestPolicyHob.Header.PolicyGuid, NULL, Buffer, &Size);
  UT_ASSERT_NOT_EFI_ERROR (Status);
  UT_ASSERT_MEM_EQUAL (Buffer, mTestPolicyHob.Data, sizeof (Buffer));
  Status = CommonRemovePolicy (&mTestPolicyHob.Header.PolicyGuid);
  UT_ASSERT_NOT_EFI_ERROR (Status);
  return UNIT_TEST_PASSED;
}

UNIT_TEST_STATUS
EFIAPI
HobPolicyBorrowTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;
  UINT8       Buffer[sizeof (mTestPolicyHob.Data)];
  UINT16      Size;

  InitTestPolicyHob ();
  Status = IngestPoliciesFromHob (NULL);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  SetMem (mTestPolicyHob.Data, sizeof (mTestPolicyHob.Data), 0xA5);
  Size   = sizeof (Buffer);
  Status = CommonGetPolicy (&mTestPolicyHob.Header.PolicyGuid, NULL, Buffer, &Size);
  UT_ASSERT_NOT_EFI_ERROR (Status);
  UT_ASSERT_EQUAL (Buffer[0], 0xA5);
  return UNIT_TEST_PASSED;
}

UNIT_TEST_STATUS
EFIAPI
MultipleHobPolicyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  struct {
    struct {
      EFI_HOB_GUID_TYPE    GuidHob;
      POLICY_HOB_HEADER    Header;
      UINT8                Data[8];
    } Hob[2];
    EFI_HOB_GENERIC_HEADER    End;
  }           List;
  EFI_STATUS  Status;
  UINT8       Buffer[8];
  UINT16      Size;
  UINTN       Index;

  InitTestPolicyHob ();
  CopyMem (&List.Hob[0], &mTestPolicyHob, sizeof (List.Hob[0]));
  CopyMem (&List.Hob[1], &mTestPolicyHob, sizeof (List.Hob[1]));
  List.Hob[1].Header.PolicyGuid.Data1 = 1;
  SetMem (List.Hob[1].Data, sizeof (List.Hob[1].Data), 0x33);
  List.End        = mTestPolicyHob.End;
  mFirstPolicyHob = &List.Hob[0].GuidHob;

  Status = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  for (Index = 0; Index < 2; Index++) {
    SetMem (List.Hob[Index].Data, sizeof (List.Hob[Index].Data), 0);
    Size   = sizeof (Buffer);
    Status = CommonGetPolicy (&List.Hob[Index].Header.PolicyGuid, NULL, Buffer, &Size);
    UT_ASSERT_NOT_EFI_ERROR (Status);
    UT_ASSERT_EQUAL (Buffer[0], (Index == 0) ? 0x5A : 0x33);
  }

  return UNIT_TEST_PASSED;
}

UNIT_TEST_STATUS
EFIAPI
EmptyHobPolicyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;

  mTestPolicyHobPresent = FALSE;
  Status                = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_NOT_EFI_ERROR (Status);
  UT_ASSERT_TRUE (IsListEmpty (&mPolicyListHead));
  return UNIT_TEST_PASSED;
}

UNIT_TEST_STATUS
EFIAPI
InvalidHobPolicyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;

  InitTestPolicyHob ();
  mTestPolicyHob.GuidHob.Header.HobLength = sizeof (EFI_HOB_GUID_TYPE) - 1;
  Status                                  = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_EQUAL (Status, EFI_COMPROMISED_DATA);

  mTestPolicyHob.GuidHob.Header.HobLength = sizeof (EFI_HOB_GUID_TYPE) + sizeof (POLICY_HOB_HEADER) - 1;
  Status                                  = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_EQUAL (Status, EFI_COMPROMISED_DATA);

  mTestPolicyHob.GuidHob.Header.HobLength = sizeof (EFI_HOB_GUID_TYPE) + sizeof (POLICY_HOB_HEADER);
  Status                                  = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_EQUAL (Status, EFI_COMPROMISED_DATA);

  mTestPolicyHob.GuidHob.Header.HobLength = sizeof (EFI_HOB_GUID_TYPE) + sizeof (POLICY_HOB_HEADER) + sizeof (mTestPolicyHob.Data);
  mTestPolicyHob.Header.PolicySize        = sizeof (mTestPolicyHob.Data) + 1;
  Status                                  = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_EQUAL (Status, EFI_COMPROMISED_DATA);

  mTestPolicyHob.Header.PolicySize = 0;
  Status                           = PolicyTraditionalMmEntry (NULL, NULL);
  UT_ASSERT_EQUAL (Status, EFI_COMPROMISED_DATA);
  return UNIT_TEST_PASSED;
}

/**
  Callback for a policy notification event. This logs information about the
  callback event for testing purposes.

  @param[in]  PolicyGuid        The GUID of the policy being notified.
  @param[in]  EventTypes        The events that occurred for the notification.
  @param[in]  CallbackHandle    The handle for the callback being invoked.
**/
VOID
EFIAPI
GenericNotify (
  IN CONST EFI_GUID  *PolicyGuid,
  IN UINT32          EventTypes,
  IN VOID            *CallbackHandle
  )
{
  POLICY_NOTIFY_ENTRY  *Entry;
  VOID                 *Policy;
  EFI_STATUS           Status;

  Entry = (POLICY_NOTIFY_ENTRY *)CallbackHandle;
  ASSERT (Entry->Signature == POLICY_NOTIFY_ENTRY_SIGNATURE);

  Notifications[NotificationsCount].Guid     = *PolicyGuid;
  Notifications[NotificationsCount].Events   = EventTypes;
  Notifications[NotificationsCount].Priority = Entry->Priority;
  NotificationsCount++;

  //
  // For tests where we want to update the policy during a notification. First,
  // remove this entry in the notification list to avoid infinite loops.
  //

  if (NotifyCountUpdateRemove == NotificationsCount) {
    Status = CommonUnregisterNotify (CallbackHandle);
    ASSERT (!EFI_ERROR (Status));
    Policy = AllocatePool (10);
    ASSERT (Policy != NULL);
    Status = CommonSetPolicy (PolicyGuid, POLICY_ATTRIBUTE_FINALIZED, Policy, 10);
    ASSERT (!EFI_ERROR (Status));
  }
}

/**
  Tests the basics of the notify callbacks.

  @param[in]  Context                     Unused.

  @retval   UNIT_TEST_PASSED              Test passed.
  @retval   UNIT_TEST_ERROR_TEST_FAILED   Test failed.
**/
UNIT_TEST_STATUS
EFIAPI
SimpleNotifyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;
  VOID        *Handle;
  VOID        *Policy;
  EFI_GUID    TestGuid0 = {
    0x93c7693d, 0xc072, 0x4b98, { 0xb1, 0x83, 0x18, 0x3d, 0xfe, 0xd5, 0x90, 0x5a }
  };
  EFI_GUID    TestGuid1 = {
    0xba63f0a3, 0x5058, 0x4daf, { 0x9e, 0x12, 0x54, 0x03, 0x81, 0xa1, 0x59, 0x6c }
  };
  EFI_GUID    TestGuid2 = {
    0xd122d807, 0xdacd, 0x4586, { 0x93, 0xa8, 0xa7, 0xc8, 0x99, 0x13, 0xe4, 0x82 }
  };

  //
  // Setup a basic notify.
  //

  Status = CommonRegisterNotify (
             &TestGuid0,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid1,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid2,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 0);

  Policy = AllocatePool (10);
  UT_ASSERT_NOT_NULL (Policy);
  Status = CommonSetPolicy (&TestGuid0, 0, Policy, 10);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 1);
  UT_ASSERT_MEM_EQUAL (&Notifications[0].Guid, &TestGuid0, sizeof (EFI_GUID));
  UT_ASSERT_EQUAL (Notifications[0].Events, POLICY_NOTIFY_SET);

  Policy = AllocatePool (10);
  UT_ASSERT_NOT_NULL (Policy);
  Status = CommonSetPolicy (&TestGuid1, POLICY_ATTRIBUTE_FINALIZED, Policy, 10);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 2);
  UT_ASSERT_MEM_EQUAL (&Notifications[1].Guid, &TestGuid1, sizeof (EFI_GUID));
  UT_ASSERT_EQUAL (Notifications[1].Events, POLICY_NOTIFY_SET | POLICY_NOTIFY_FINALIZED);

  Policy = AllocatePool (10);
  UT_ASSERT_NOT_NULL (Policy);
  Status = CommonSetPolicy (&TestGuid2, 0, Policy, 10);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 3);
  UT_ASSERT_MEM_EQUAL (&Notifications[2].Guid, &TestGuid2, sizeof (EFI_GUID));
  UT_ASSERT_EQUAL (Notifications[2].Events, POLICY_NOTIFY_SET);

  //
  // Remove a policy
  //

  Status = CommonRemovePolicy (&TestGuid2);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 4);
  UT_ASSERT_MEM_EQUAL (&Notifications[3].Guid, &TestGuid2, sizeof (EFI_GUID));
  UT_ASSERT_EQUAL (Notifications[3].Events, POLICY_NOTIFY_REMOVED);

  return UNIT_TEST_PASSED;
}

/**
  Tests the priority mechanism of the notify callbacks.

  @param[in]  Context                     Unused.

  @retval   UNIT_TEST_PASSED              Test passed.
  @retval   UNIT_TEST_ERROR_TEST_FAILED   Test failed.
**/
UNIT_TEST_STATUS
EFIAPI
NotifyPriorityTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;
  VOID        *Handle;
  VOID        *Policy;
  EFI_GUID    TestGuid = {
    0xf0192692, 0xd698, 0x4955, { 0xaf, 0xa4, 0xd5, 0xb0, 0xed, 0xa1, 0x38, 0x13 }
  };

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY - 1,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY + 1,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Policy = AllocatePool (10);
  UT_ASSERT_NOT_NULL (Policy);
  Status = CommonSetPolicy (&TestGuid, 0, Policy, 10);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 3);
  UT_ASSERT_MEM_EQUAL (&Notifications[0].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_MEM_EQUAL (&Notifications[1].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_MEM_EQUAL (&Notifications[2].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_EQUAL (Notifications[0].Events, POLICY_NOTIFY_SET);
  UT_ASSERT_EQUAL (Notifications[1].Events, POLICY_NOTIFY_SET);
  UT_ASSERT_EQUAL (Notifications[2].Events, POLICY_NOTIFY_SET);
  UT_ASSERT_EQUAL (Notifications[0].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY - 1);
  UT_ASSERT_EQUAL (Notifications[1].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY);
  UT_ASSERT_EQUAL (Notifications[2].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY + 1);

  return UNIT_TEST_PASSED;
}

/**
  Tests editing the policy in a callback.

  @param[in]  Context                     Unused.

  @retval   UNIT_TEST_PASSED              Test passed.
  @retval   UNIT_TEST_ERROR_TEST_FAILED   Test failed.
**/
UNIT_TEST_STATUS
EFIAPI
EditingNotifyTest (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  EFI_STATUS  Status;
  VOID        *Handle;
  VOID        *Policy;
  EFI_GUID    TestGuid = {
    0xd71e9bc1, 0x56bf, 0x4ed1, { 0xaf, 0x1c, 0x52, 0x67, 0xf1, 0xfe, 0xed, 0xce }
  };

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY - 1,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  Status = CommonRegisterNotify (
             &TestGuid,
             POLICY_NOTIFY_ALL,
             POLICY_NOTIFY_DEFAULT_PRIORITY + 1,
             GenericNotify,
             &Handle
             );

  UT_ASSERT_NOT_EFI_ERROR (Status);

  NotifyCountUpdateRemove = 2;

  Policy = AllocatePool (10);
  UT_ASSERT_NOT_NULL (Policy);
  Status = CommonSetPolicy (&TestGuid, 0, Policy, 10);
  UT_ASSERT_NOT_EFI_ERROR (Status);

  UT_ASSERT_EQUAL (NotificationsCount, 4);
  UT_ASSERT_MEM_EQUAL (&Notifications[0].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_MEM_EQUAL (&Notifications[1].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_MEM_EQUAL (&Notifications[2].Guid, &TestGuid, sizeof (EFI_GUID));
  UT_ASSERT_MEM_EQUAL (&Notifications[3].Guid, &TestGuid, sizeof (EFI_GUID));

  UT_ASSERT_EQUAL (Notifications[0].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY - 1);
  UT_ASSERT_EQUAL (Notifications[0].Events, POLICY_NOTIFY_SET);

  UT_ASSERT_EQUAL (Notifications[1].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY);
  UT_ASSERT_EQUAL (Notifications[1].Events, POLICY_NOTIFY_SET);

  UT_ASSERT_EQUAL (Notifications[2].Events, POLICY_NOTIFY_SET | POLICY_NOTIFY_FINALIZED);
  UT_ASSERT_EQUAL (Notifications[2].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY - 1);

  UT_ASSERT_EQUAL (Notifications[3].Events, POLICY_NOTIFY_SET | POLICY_NOTIFY_FINALIZED);
  UT_ASSERT_EQUAL (Notifications[3].Priority, POLICY_NOTIFY_DEFAULT_PRIORITY + 1);

  return UNIT_TEST_PASSED;
}

/**
  Initialize the unit test framework, suite, and unit tests for the
  sample unit tests and run the unit tests.

  @retval  EFI_SUCCESS           All test cases were dispatched.
  @retval  EFI_OUT_OF_RESOURCES  There are not enough resources available to
                                 initialize the unit tests.
**/
EFI_STATUS
EFIAPI
UefiTestMain (
  VOID
  )
{
  EFI_STATUS                  Status;
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      PolicyNotifyTests;

  Framework                          = NULL;
  mMmst.MmInstallProtocolInterface   = TestInstallProtocol;
  mMmst.MmUninstallProtocolInterface = TestUninstallProtocol;

  DEBUG ((DEBUG_INFO, "%a v%a\n", UNIT_TEST_NAME, UNIT_TEST_VERSION));

  //
  // Start setting up the test framework for running the tests.
  //
  Status = InitUnitTestFramework (&Framework, UNIT_TEST_NAME, gEfiCallerBaseName, UNIT_TEST_VERSION);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Failed in InitUnitTestFramework. Status = %r\n", Status));
    goto EXIT;
  }

  //
  // Populate the PolicyNotifyTests Unit Test Suite.
  //
  Status = CreateUnitTestSuite (&PolicyNotifyTests, Framework, "Policy Notification Tests", "DxeMmPolicy.Notify", NULL, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Failed in CreateUnitTestSuite for PolicyNotifyTests\n"));
    Status = EFI_OUT_OF_RESOURCES;
    goto EXIT;
  }

  AddTestCase (PolicyNotifyTests, "Test of basic policy notifications", "SimpleNotifyTest", SimpleNotifyTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Test of policy priority", "NotifyPriorityTest", NotifyPriorityTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Tests more complex use cases of notifications", "EditingNotifyTest", EditingNotifyTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Copy HOB policy data for MM", "HobPolicyCopyTest", HobPolicyCopyTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Retain HOB policy data for DXE", "HobPolicyBorrowTest", HobPolicyBorrowTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Copy multiple policy HOBs", "MultipleHobPolicyTest", MultipleHobPolicyTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Copy an empty policy HOB list", "EmptyHobPolicyTest", EmptyHobPolicyTest, NULL, PolicyServiceCleanup, NULL);
  AddTestCase (PolicyNotifyTests, "Reject malformed policy HOBs", "InvalidHobPolicyTest", InvalidHobPolicyTest, NULL, PolicyServiceCleanup, NULL);

  //
  // Execute the tests.
  //
  Status = RunAllTestSuites (Framework);

EXIT:
  if (Framework) {
    FreeUnitTestFramework (Framework);
  }

  return Status;
}

/**
  Standard POSIX C entry point for host based unit test execution.
**/
int
main (
  int   argc,
  char  *argv[]
  )
{
  return UefiTestMain ();
}
