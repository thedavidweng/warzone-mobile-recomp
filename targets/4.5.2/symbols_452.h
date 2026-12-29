/* targets/4.5.2/symbols_452.h — Known symbols of libgame.so 4.5.2 (build 22729281).
 * The single place for named image offsets; hooks and reverse-engineering tools share it
 * (docs/reverse-engineering.md). Names are assigned by us, not original symbols:
 * only add one when its behaviour has been observed, otherwise keep the raw address.
 *   FN_   function entry        SITE_  instruction inside a function
 *   G_    global in .data/.bss  GOT_   .got slot holding the global's address */
#pragma once

/* Boot, CDNi, curl */
#define FN_ArxanBootGuard                              0x10e3710ull
#define FN_CDNi_IsGpuSupported                         0x127e054ull
#define FN_CDNi_IsMemorySupported                      0x127ee28ull
#define FN_CDNi_ShardXxh64                             0x1330108ull
#define FN_CDNi_DecodeManifest                         0x12fa95cull
#define FN_curl_easy_setopt                            0x46caa04ull
#define FN_curl_easy_setopt_2                          0x52085b4ull  /* second libcurl copy */
#define G_cdniState                                    0x5759db8ull  /* u32 state, next, prev; 24 = Idle */
#define G_cdniStateNames                               0x5337bf0ull
#define G_cdniPrompt                                   0x575a590ull
#define G_cdniError                                    0x5998a68ull
#define G_packRegistry                                 0x575a880ull  /* ptr; u16 count +0x22, records +0x50, stride 0x78 */

/* Errors */
#define FN_Com_FatalError                              0x12a1104ull
#define FN_Com_Error                                   0x3a55cc4ull
#define FN_SV_KickClient                               0x3cc9fbcull  /* x0 = client slot, x1 = &reason hash */
#define FN_Com_Disconnect                              0x3a55818ull  /* shares the Com_Error longjmp tail */
#define G_comErrorText                                 0xbeb489cull
#define G_errorNotice                                  0xc04d7e0ull  /* banner shown after returning to the lobby */
#define G_errorNoticePending                           0xbeb089cull

/* LUI and Lua */
#define FN_LUI_Frame                                   0x337c1c0ull
#define FN_LUI_Reinit                                  0x33790e8ull
#define FN_LUI_RequestRestart                          0x337c03cull
#define FN_LUI_RefreshButtonPrompts                    0x337ea60ull
#define FN_LUI_GetKeyPromptText                        0x3abc700ull
#define FN_lua_load                                    0x4490778ull
#define FN_lua_pcall                                   0x4486bc4ull
#define FN_lua_tolstring                               0x4483720ull
#define FN_lua_pushinteger                             0x44844a0ull
#define FN_lua_pushboolean                             0x448487cull
#define G_luaErrorCallbacks                            0xae8c490ull  /* ptr */
#define G_luiPhase                                     0x5f99138ull
#define GOT_luaState                                   0x54bcd08ull

/* Fences and frontend room */
#define FN_Fence_ReadState                             0x36af83cull
#define FN_Fence_PassCheck                             0x36ae29cull
#define G_fenceTable                                   0xb2a6880ull  /* stride 0x1f0 per controller */
#define FN_FrontEnd_ManagerFrame                       0x3aae118ull
#define FN_FrontEnd_StartLocalServer                   0x3cc990cull
#define FN_FrontEnd_UpdatePreviewWeapon                0x355ca54ull
#define SITE_FrontEndFenceReturnA                      0x3aae2a0ull
#define SITE_FrontEndFenceReturnB                      0x3aae2b0ull
#define G_frontEndState                                0xc115e60ull
#define GOT_frontEndEnabled                            0x54d9b10ull
#define GOT_frontEndClientCount                        0x54bcd30ull
#define GOT_frontEndClientActive                       0x54bcd38ull
#define GOT_frontEndClients                            0x54bcd40ull

/* Game mode and session */
#define FN_Session_ManagerTick                         0x1617e74ull
#define FN_Session_HostStart                           0x1621ab0ull
#define FN_GameMode_GetGametypeList                    0x3ab2464ull
#define FN_GameMode_GetDefaultGametype                 0x3ab0cccull
#define FN_GameMode_SetGametype                        0x1e51c3cull  /* x0 = gametype hash */
#define FN_GameMode_LoadsAsync                         0x3abaf4cull  /* feature bit 77 of the current mode */
#define G_currentGametype                              0x6ba3db0ull  /* ptr; recipe buffer +0x30, max agents +0x4b4a */
#define G_gametypeList                                 0xc115e88ull  /* ptr; rebuilt by GameMode_GetGametypeList when null */
#define G_gameMode                                     0xc115ea8ull  /* u8; 10 = br_mgl and frontend, 11 = mp_mgl */
#define G_pendingGameMode                              0xc115eb0ull
#define G_modeApplyGate                                0xc0ea0c0ull

/* Party */
#define FN_Party_GetActive                             0x1601ffcull
#define FN_Party_GetBotParty                           0x375bda4ull
#define FN_Party_ApplyBotRequest                       0x162a90cull
#define FN_Party_InitDataBuffers                       0x15d8a74ull
#define FN_Party_InitLan                               0x16167d0ull  /* sets party +0x441a */
#define FN_Party_IsFull                                0x1623de0ull
#define FN_Party_RemoveMember                          0x16140c8ull
#define FN_Party_MakeLeaveReason                       0x1640788ull
#define FN_Party_Leave                                 0x1610b78ull
#define FN_Party_PumpPackets                           0x1397098ull
#define FN_PartyHost_StartLobby                        0x1623564ull
#define FN_PartyHost_StartParty                        0x1623634ull
#define FN_PartyHost_AdvertiseNewMember                0x381400cull
#define FN_PartyHost_FinalizeNewMember                 0x160c9f8ull
#define FN_PartyJoin_Direct                            0x162c0fcull
#define FN_Live_IsInSystemlinkLobby                    0x375bd94ull
#define FN_Live_IsOnlineReady                          0x375afccull
#define FN_Live_GetXuid                                0x366fec4ull
#define FN_Live_GetGamertag                            0x3670518ull
#define G_lobbyParty                                   0x613a4f0ull  /* XSESSION_INFO +0, members +0x20f8, limit +0x4410, host +0x4418, active +0x4419 */
#define GOT_partyJoin                                  0x54bd7b0ull

/* Client */
#define FN_CL_SetState                                 0x15e4a58ull
#define FN_CL_Disconnect                               0x15d6268ull
#define FN_CL_DropConnection                           0x15d9fb8ull
#define FN_CL_Connect_Party                            0x15e465cull
#define FN_CL_PacketPump                               0x3ba15f8ull
#define FN_CL_WaitOnlineServices                       0x3b66f1cull
#define FN_CL_InitWorldAndMap                          0x3a876a0ull  /* contains an inline 41 KB Arxan block at 0x3a87724 */
#define FN_CL_GamepadViewAngles                        0x15cd90cull
#define FN_CL_GamepadMove                              0x137688cull
#define FN_CL_LookDelta                                0x15b6ab8ull
#define FN_CL_SendMenuResponse                         0x21cca38ull  /* (client, menu, value) */
#define FN_CL_IsThirdPerson                            0x1f6e840ull
#define SITE_CL_ThirdPersonCall                        0x2326aacull  /* player state in x24 */
#define FN_UI_EarlyRestart                             0x1384370ull
#define FN_UI_PrepareRestart                           0x1384ee4ull
#define FN_UI_RestartInit                              0x138456cull
#define GOT_clientConnections                          0x54bb7e8ull  /* stride 0x1ec, state +8 */
#define GOT_cls                                        0x54bb7f8ull
#define GOT_clientActive                               0x54bcfd8ull  /* cl*[4]; pitch +0x137dc, yaw +0x137e0, key +0x138d0 */
#define G_clsState                                     0xcdcd768ull
#define G_networkState                                 0x67efe20ull

/* Server */
#define FN_SV_SpawnServer                              0x3ce8becull
#define FN_SV_RequestSpawn                             0x3cc9780ull
#define FN_SV_Frame                                    0x3cf10e0ull
#define FN_SV_PacketDispatch                           0x3cefbe0ull
#define FN_SV_DirectConnect                            0x3ccc9b0ull
#define FN_SV_ClientEnterWorld                         0x3cd0a00ull
#define FN_SV_SendClientGameState                      0x3cd53bcull
#define FN_SV_GetClientTeam                            0x3cd7598ull
#define FN_SV_AddTestClient                            0x3cd64e8ull
#define FN_SV_AddBot                                   0x3cd6960ull
#define FN_SV_InitBotClient                            0x3cd9fc4ull
#define FN_SV_BotSystem_Frame                          0x2678d48ull
#define FN_SV_BotSystem_Frame2                         0x2679648ull
#define FN_Com_ShutdownServer                          0x3a5462cull
#define FN_Com_UnloadWorld                             0x138462cull
#define G_ecsWorldUpdateCounter                        0xbeb07f4ull
#define G_botSystem                                    0x74a93e0ull  /* ptr */
#define GOT_svMaxClients                               0x54cafa8ull
#define GOT_svClients                                  0x54cafb0ull  /* client*[]; bot AI +0x6c0, bot marker +0xb668 */
#define GOT_svStatic                                   0x54d1118ull

/* Networking */
#define FN_NET_OutOfBandPrint                          0x3ba1708ull
#define FN_NET_SendPacket                              0x3badfa0ull
#define FN_NET_GetRouterPacket                         0x3bae068ull
#define FN_NET_InitPacket                              0x3babb00ull
#define FN_NET_ParseOobToken                           0x3b8d19cull
#define FN_NET_MarkChannelConnected                    0x1b2fee8ull
#define FN_Info_SetValueForKey_Xuid                    0x3f248c4ull
#define FN_Info_ValueForKey                            0x3f244bcull
#define FN_bdNet_SetStatus                             0x4222158ull
#define FN_bdNet_Pump                                  0x42226a0ull
#define FN_bdNetStartParams_ctor                       0x4231748ull
#define FN_NetConstStrings_Deserialize                 0x1730230ull
#define G_ncsListCount                                 0xb23c884ull
#define G_ncsEntryCount                                0xb23c888ull
#define G_ncsChecksum1                                 0xb23d0e4ull
#define G_ncsChecksum2                                 0xb23c88cull

/* Bots and gameplay */
#define FN_BotThink                                    0x2972f8cull
#define FN_BotUserCmd                                  0x29731d4ull
#define FN_Bot_BuildUserCmd                            0x265d564ull  /* (sv_client_t *, usercmd_s *) */
#define FN_Bot_SetDifficulty                           0x265ea3cull  /* (bot_data_t *, level) */
#define FN_Bot_SetDifficultySetting                    0x265ee8cull  /* (bot_data_t *, name, value) */
#define FN_ClientThink_real                            0x2979ad4ull
#define FN_G_Damage                                    0x2a64c80ull
#define FN_G_TeleportEntity                            0x2990840ull
#define GOT_level                                      0x54bfb78ull  /* time +0x7c */
#define GOT_gEntities                                  0x54bf0d0ull  /* stride 0x6f0 */

/* Weapons */
#define FN_GWeaponMap_Limit                            0x2064cc8ull
#define FN_BgWeaponMap_Get                             0x2900b44ull
#define FN_BG_GetWeaponClass                           0x2005cc8ull
#define FN_BG_ParseWeaponName                          0x1ff3e3cull
#define FN_BG_FindWeaponSlot                           0x1f8963cull
#define FN_BG_EquipWeapon                              0x1f8a924ull
#define FN_BG_GetWeaponEventHandler                    0x27bbe44ull
#define FN_G_GivePlayerWeapon                          0x28fdc54ull
#define FN_G_GiveWeaponMaxAmmo                         0x27cdc9cull
#define FN_G_DropWeapon                                0x27d11b4ull
#define FN_G_SpawnWeaponItem                           0x27d0e34ull
#define FN_G_SetItemOrigin                             0x28f5008ull
#define FN_Weapon_RegisterCallback                     0x28fe554ull
#define G_weaponCount                                  0x6cb1ab0ull
#define G_weaponEntries                                0x6cb1ac0ull
#define G_weaponMapLimit                               0xd467dc0ull  /* u16 */
#define GOT_weaponDefs                                 0x54bd128ull

/* Dvars: slot -> dvar_t **, value at +0x28 */
#define GOT_dvar_onlinegame                            0x54bd790ull
#define GOT_dvar_systemlink                            0x54bd798ull
#define GOT_dvar_xblive_privatematch                   0x54bd7b8ull  /* its dvar is also the start of the dvar pool, stride 0x58 */
#define GOT_dvar_mapname                               0x54be5e8ull
#define GOT_dvar_maxclients                            0x54be870ull
#define FN_Dvar_RegisterInt                            0x3f15e1cull  /* (hash, value, min, max, flags, description) -> dvar_t * */
#define G_dvar_sv_wait                                 0x600f968ull
#define G_frameRateTarget                              0x56268c8ull

/* Omnvars and stats */
#define FN_Omnvar_InitRegistry                         0x2b0e1c4ull  /* (category, gametype, session) */
#define FN_Omnvar_IsRegistryActive                     0x2b0cdf4ull
#define FN_Omnvar_FindIndex                            0x2b0f170ull
#define FN_LuaOmnvar_GetInt                            0x341db10ull
#define FN_LuaOmnvar_Exists                            0x341dd78ull
#define G_omnvarBuckets                                0x7b12880ull  /* int[4096] */
#define G_omnvarEntries                                0x7b6d880ull  /* { u64 hash, int next } */
#define G_omnvarDescs                                  0x7b16880ull  /* stride 0x30 */
#define FN_Stats_BindDdl                               0x331aaecull
#define G_statsBufferSize                              0xc13b090ull
#define G_statsTasks                                   0xc1de450ull  /* stride 0x68 */
#define G_statsHandles                                 0xc1df520ull  /* stride 16 */
#define G_statsSlots                                   0xc1df528ull  /* stride 16 */
#define GOT_statsBuffers                               0x54bcb10ull  /* stride 0x248 */

/* Assets */
#define FN_DB_FindXAssetHeader                         0x19a9930ull
#define FN_DB_LinkXAsset                               0x19ab1f8ull  /* w0 = asset type; holds the asset table's write lock */
#define SITE_DB_FindFreeAssetEntry                     0x13c3a4cull  /* scan of G_assetEntries from its start: x11 = entry, x12 = -index */
#define G_assetEntries                                 0x5c12000ull  /* 51200 of 16 bytes; bit 0 of the first byte = used */
#define FN_DB_BindPackedAssets                         0x40b7adcull  /* (job: u64 *assets, +0x10 first, +0x14 end) */
#define G_packTables                                   0xdb32508ull  /* stride 0x1e8; +0x98 sorted rows, +0xa0 rows, +0xa8 rows of 20 bytes by hash, +0x1e0 u16 pack */
#define G_packTableOrder                               0xdb56610ull  /* s32 table numbers */
#define G_packTableCount                               0xdb5658cull
#define GOT_streamingLock                              0x54befa8ull  /* -> recursive lock word: owner | depth << 12 | waiters << 30 | held << 31 */
#define FN_RecursiveLock_Acquire                       0x4395998ull
#define FN_RecursiveLock_WakeNext                      0x4395ad8ull
#define FN_DB_LoadZonesForMap                          0x199efacull
#define FN_DB_LoadXAssets                              0x1aafb68ull
#define FN_Load_XAsset                                 0x17a7880ull
#define G_assetTypeNames                               0x53e3458ull

/* Rendering */
#define FN_R_ClampResolutionPreset                     0x2ef61f8ull
#define FN_R_SetSceneSize                              0x2eaf78cull
#define FN_Com_SetFrameRateTarget                      0x13d1de4ull
#define FN_SwappyVkFallback_doQueuePresent             0x52ca4d0ull
#define FN_SwappyVkGoogleDisplayTiming_doQueuePresent  0x52ca930ull
#define FN_hkReferencedObject_removeReference          0x5043c68ull

/* File streaming */
#define FN_FileStream_SubmitReads                      0x1cd4e3cull  /* returns at once while another thread submits */
#define G_fileStreamManager                            0x6a9ffb8ull

/* Threads, events and workers */
#define FN_Sys_SpawnThread                             0x3ed21c8ull
#define FN_Sys_RequestThreadStop                       0x3ed2140ull
#define FN_Sys_IsThreadStopped                         0x3ed2170ull
#define FN_Sys_StopEngineThread35                      0x3bf06f8ull
#define FN_Sys_SetEvent                                0x3ed2c04ull
#define FN_Sys_ResetEvent                              0x3ed2c58ull
#define FN_Sys_CreateEvent                             0x3ed2c88ull
#define FN_Sys_DestroyEvent                            0x3ed2cdcull
#define FN_Sys_WaitEventTimeout                        0x3ed2d04ull
#define FN_Sys_WaitEvent                               0x3ed2ea4ull
#define FN_Sys_FutexWait                               0x3ed2350ull
#define FN_Sys_FutexWake                               0x3ed2f18ull
#define FN_Sys_InitWorkers                             0x3bdb63cull
#define FN_Sys_WorkerThread                            0x3bdb79cull
#define FN_Sys_CheckWorkerCount                        0x3bdbb54ull
#define FN_Sys_GetWorkerSlot                           0x25385f8ull
#define FN_WorkerWakeWait                              0x3bef550ull
#define FN_WorkerWakeSet                               0x3bef5b8ull
#define FN_WorkerWakeReset                             0x3bef5e8ull
#define G_workerDescs                                  0xc309fe8ull  /* stride 0x30 */
#define G_workerSleepCount                             0xc30aa94ull
#define G_thread35Wake                                 0xc30aaf0ull
#define GOT_dvar_workerCount                           0x54d4788ull

/* Script strings */
#define FN_FixedHeap_Reset                             0x365d340ull
#define FN_FixedHeap_Alloc                             0x365d3ccull
#define FN_FixedHeap_Free                              0x365e05cull
#define FN_SL_ConvertFromString                        0x3c8ed50ull
#define G_scriptStringHeap                             0xcdcc480ull
