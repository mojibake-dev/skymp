#include "PropertyBindingFactory.h"

#include "ActorFateBinding.h"
#include "ActorNeighborsBinding.h"
#include "AliasFillsBinding.h"
#include "AngleBinding.h"
#include "AppearanceBinding.h"
#include "BaseDescBinding.h"
#include "BodyRestBinding.h"
#include "CellFollowsBinding.h"
#include "CellHostsBinding.h"
#include "CellLeftHoursBinding.h"
#include "ChangeFormRecordBinding.h"
#include "ConsoleCommandsAllowedBinding.h"
#include "CrimeRecordBinding.h"
#include "CustomPropertyBinding.h"
#include "EquipmentBinding.h"
#include "GameTimeBinding.h"
#include "IdxBinding.h"
#include "InventoryBinding.h"
#include "IsDeadBinding.h"
#include "IsDeletedBinding.h"
#include "IsDisabledBinding.h"
#include "IsOnlineBinding.h"
#include "IsOpenBinding.h"
#include "LastAnimEventBinding.h"
#include "LocationalDataBinding.h"
#include "NeighborsBinding.h"
#include "OnlinePlayersBinding.h"
#include "PercentagesBinding.h"
#include "PosBinding.h"
#include "ProfileIdBinding.h"
#include "QuestRunsBinding.h"
#include "QuestStagesBinding.h"
#include "RefStateSeqBinding.h"
#include "RespawnFatedBinding.h"
#include "RespawnPercentagesBinding.h"
#include "RunningEffectsBinding.h"
#include "ScriptStateBinding.h"
#include "ScriptVariablesBinding.h"
#include "ShoutsBinding.h"
#include "SpawnDelayBinding.h"
#include "SpawnPointBinding.h"
#include "StaffRankBinding.h"
#include "StreamCountersBinding.h"
#include "TemplateChainBinding.h"
#include "TypeBinding.h"
#include "VendorResetDayBinding.h"
#include "WorldFormsBinding.h"
#include "WorldGlobalsBinding.h"
#include "WorldOrCellDescBinding.h"

std::map<std::string, std::shared_ptr<PropertyBinding>>
PropertyBindingFactory::CreateStandardPropertyBindings()
{
  std::map<std::string, std::shared_ptr<PropertyBinding>> result;
  result["actorNeighbors"] = std::make_shared<ActorNeighborsBinding>();
  result["angle"] = std::make_shared<AngleBinding>();
  result["appearance"] = std::make_shared<AppearanceBinding>();
  result["baseDesc"] = std::make_shared<BaseDescBinding>();
  result["equipment"] = std::make_shared<EquipmentBinding>();
  result["cellHosts"] = std::make_shared<CellHostsBinding>();
  result["cellFollows"] = std::make_shared<CellFollowsBinding>();
  result["streamCounters"] = std::make_shared<StreamCountersBinding>();
  result["actorFate"] = std::make_shared<ActorFateBinding>();
  result["bodyRest"] = std::make_shared<BodyRestBinding>();
  result["changeFormRecord"] = std::make_shared<ChangeFormRecordBinding>();
  result["scriptState"] = std::make_shared<ScriptStateBinding>();
  result["gameTime"] = std::make_shared<GameTimeBinding>();
  result["inventory"] = std::make_shared<InventoryBinding>();
  result["isDead"] = std::make_shared<IsDeadBinding>();
  result["respawnFated"] = std::make_shared<RespawnFatedBinding>();
  result["isDisabled"] = std::make_shared<IsDisabledBinding>();
  result["isOnline"] = std::make_shared<IsOnlineBinding>();
  result["isOpen"] = std::make_shared<IsOpenBinding>();
  result["locationalData"] = std::make_shared<LocationalDataBinding>();
  result["neighbors"] = std::make_shared<NeighborsBinding>();
  result["onlinePlayers"] = std::make_shared<OnlinePlayersBinding>();
  result["percentages"] = std::make_shared<PercentagesBinding>();
  result["pos"] = std::make_shared<PosBinding>();
  result["profileId"] = std::make_shared<ProfileIdBinding>();
  result["spawnPoint"] = std::make_shared<SpawnPointBinding>();
  result["type"] = std::make_shared<TypeBinding>();
  result["worldOrCellDesc"] = std::make_shared<WorldOrCellDescBinding>();
  result["idx"] = std::make_shared<IdxBinding>();
  result["consoleCommandsAllowed"] =
    std::make_shared<ConsoleCommandsAllowedBinding>();
  result["staffRank"] = std::make_shared<StaffRankBinding>();
  result["spawnDelay"] = std::make_shared<SpawnDelayBinding>();
  result["templateChain"] = std::make_shared<TemplateChainBinding>();
  result["lastAnimEvent"] = std::make_shared<LastAnimEventBinding>();
  result["respawnPercentages"] = std::make_shared<RespawnPercentagesBinding>();
  result["runningEffects"] = std::make_shared<RunningEffectsBinding>();
  result["shouts"] = std::make_shared<ShoutsBinding>();
  result["crimeRecord"] = std::make_shared<CrimeRecordBinding>();
  // ADR-068 rung 4: the journal's world globals and alias fills
  result["worldGlobals"] = std::make_shared<WorldGlobalsBinding>();
  result["aliasFills"] = std::make_shared<AliasFillsBinding>();
  // and a reference's recorded ref state
  result["isDeleted"] = std::make_shared<IsDeletedBinding>();
  result["refStateSeq"] = std::make_shared<RefStateSeqBinding>();
  // ADR-068 rung 5: the journal's quest runs, quest stages and
  // condition-read script variables
  result["questRuns"] = std::make_shared<QuestRunsBinding>();
  result["questStages"] = std::make_shared<QuestStagesBinding>();
  result["scriptVariables"] = std::make_shared<ScriptVariablesBinding>();
  // the journal's kept writes to forms nobody owns
  result["worldForms"] = std::make_shared<WorldFormsBinding>();
  // the journal's kept hours at which unhosted cells were left
  result["cellLeftHours"] = std::make_shared<CellLeftHoursBinding>();
  // a merchant container's recorded restock day (ADR-063)
  result["vendorResetDay"] = std::make_shared<VendorResetDayBinding>();
  return result;
}

std::shared_ptr<PropertyBinding>
PropertyBindingFactory::CreateCustomPropertyBinding(
  const std::string& propertyName)
{
  return std::make_shared<CustomPropertyBinding>(propertyName);
}
