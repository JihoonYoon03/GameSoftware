#include "stdafx.h"
#include "StoryJournal.h"
#include "StoryArc.h"
#include "Level.h"

namespace tutorial
{
namespace
{
constexpr unsigned kGeneratorRecord = 1, kReceiverRecord = 2, kTradeRecord = 4;
constexpr unsigned kLedgerRecord = 8, kDetailLedgerRecord = 16;
} // namespace
std::vector<InvestigationRecord> StoryJournal::Collect(const GameState &state, const game::MineState &mine,
                                                       const game::ChapterOneState &chapter)
{
    std::vector<InvestigationRecord> records;
    auto add = [&](const char *id, const char *title, const char *fact, const char *unresolved = "") {
        records.push_back({id, title, fact, unresolved});
    };
    const bool legacy = !state.surfaceExploration;
    const auto stage = mine.quest.GetStage();
    if (state.homeMessageRead || (legacy && state.mainQuestStage >= MainQuestStage::MeetLia))
    {
        add("home/request", "집 단말 메시지",
            "리아가 N-0 정기 측정 중 이상한 응답이 잡혔다며 전망대 접근 코드를 보내왔다.");
    }
    if (state.gateSignalHeard)
    {
        add("observatory/voice", "전망대의 목소리",
            "관문 방향에서 들어온 수신 기록을 저장했다. 숨소리까지 내 목소리였지만, 녹음한 기억은 전혀 없다.",
            "누가 내 목소리로 그 말을 보냈는지, 왜 하필 지금 들려왔는지 아직 알 수 없다.");
    }
    if (stage >= game::MineQuestStage::TravelToMine)
    {
        add("mine/route", "겹친 통신선",
            "전망대 신호의 흔적이 인근 폐광의 낡은 통신선 주소와 겹쳐 있었다.",
            "전망대 목소리와 광산 구조 신호가 같은 발신원에서 온 것인지는 아직 단정할 수 없다.");
    }
    if (mine.powerBypassed || (legacy && mine.quest.IsPowerBypassed()))
    {
        add("mine/power", "광산 비상 전력",
            "주 갱도 끝 배전반을 우회해 비상등과 동쪽 격벽을 열었다.");
    }
    if (mine.signalRecorded || (legacy && stage >= game::MineQuestStage::InvestigateGlyph))
    {
        add("mine/signal", "벽 너머의 구조 신호",
            "오래전 실종된 탐사선의 식별 코드가 검출됐다. 전선은 벽 앞에서 끊겼는데 신호는 돌벽 안쪽에서 새어 나온다.",
            "식별자만으로는 아직 생존자가 남아 있다고 장담할 수 없다.");
    }
    if (mine.glyphRecorded || (legacy && stage >= game::MineQuestStage::CollectCoordinates))
    {
        add("mine/glyph", "돌벽의 관측자 문양",
            "지하 유적 벽면에서 소름이 돋을 만큼 나와 닮은 사람 형상을 발견해 기록했다.",
            "누가 언제 이런 문양을 새겼는지, 왜 나와 닮았는지는 알 수 없다.");
    }
    if (mine.coordinatesRecorded || (legacy && mine.quest.AreCoordinatesFound()))
    {
        add("mine/coordinates", "중계 좌표",
            "유적 안쪽 단말에서 신호가 거쳐 간 짧은 중계 좌표를 확보했다.");
    }
    if (stage == game::MineQuestStage::Complete)
    {
        add("mine/report", "헤일로 보고",
            "헤일로 수신망에 광산 좌표를 보고했다. 좌표가 멈춘 관문 N-0의 외곽 설비 목록과 일치했다.");
    }
    if (state.isPowerRestored)
    {
        add("mara/power", "남겨 둔 불빛",
            "주거 구역 동쪽 전력 장치를 손봐 마라네 집 창문에 다시 불이 들어오게 했다.");
    }
    if (state.isSideQuestComplete)
    {
        add("mara/report", "마라의 안도",
            "불이 돌아온 소식을 전했다. 아이가 자기 방에 다시 그림책을 들고 들어갔다고 한다.");
    }
    const bool generatorKnown = chapter.generatorInspected || (chapter.observedRecords & kGeneratorRecord);
    const bool receiverKnown =
        chapter.receiverInspected || chapter.convoyBriefed || (chapter.observedRecords & kReceiverRecord);
    const bool tradeKnown = chapter.tradeProofFound || (chapter.observedRecords & kTradeRecord);
    const bool ledgerKnown = chapter.ledgerFound || (chapter.observedRecords & kLedgerRecord);
    if (chapter.unlocked || generatorKnown || receiverKnown || tradeKnown || ledgerKnown)
    {
        add("frontier/facility", "설비 N-0/17",
            "광산 좌표가 가리킨 N-0/17은 관문 본체가 아니라 그 둘레에 붙은 외곽 설비 번호다.");
    }
    if (chapter.generatorRestored)
    {
        add("frontier/generator", "멈추지 않는 바늘",
            "전력이 새던 폐쇄 선로를 끊어 도시 전력을 되살렸다. 그런데 끊긴 선로의 계기판 바늘이 아직도 같은 간격으로 뛰고 있다.",
            "전기를 끊었는데도 바늘이 계속 움직이는 이유는 설명되지 않는다.");
    }
    else if (generatorKnown)
    {
        add("frontier/generator", "사라지는 전력",
            "개척지 발전기에서 폐쇄된 N-0 외곽 선로로 일정한 간격마다 전력이 빠져나가고 있었다.",
            "누가 그 전기를 끌어다 쓰는지 아직 확인하지 못했다.");
    }
    if (receiverKnown)
    {
        add("frontier/radio", "여섯 번째 목소리",
            "수로에 갇힌 운송대 인원은 다섯 명뿐인데, 끊어진 차량 수신기에서 여섯 번째 응답이 흘러나왔다.",
            "그 목소리가 앞선 교신의 되감기인지, 다른 누군가의 응답인지는 알 수 없다.");
    }
    if (chapter.convoyEvacuated || chapter.convoyRescued)
    {
        add("frontier/evacuation", "운송대 대피",
            "측량 표식을 따라 다섯 명의 운송대원을 안전 야영지까지 무사히 옮겼다.");
    }
    if (chapter.kainJoined)
    {
        add("frontier/kain", "전 경비원 카인",
            "N-0 외곽에서 근무했다는 카인이 인원을 끝까지 확인한 뒤 우리와 동행하기로 했다.");
    }
    if (chapter.portableLightRepaired)
    {
        add("frontier/light", "리아의 휴대 조명",
            "리아와 함께 낡은 휴대 조명의 접점을 고쳤다. 리아는 다음 야영 때 꼭 챙겨 가자고 했다.");
    }
    if (chapter.vehicleRepaired)
    {
        add("frontier/vehicle", "살아난 운송 차량",
            "수로에 묶여 있던 운송 차량의 구동계를 고쳐 두었다. 이제 운송대가 차를 몰고 돌아갈 수 있다.");
    }
    if (tradeKnown)
    {
        add("frontier/trade", "수상한 매입 기록",
            "정체를 숨긴 구매자가 N-0/17 외곽 부품을 시세보다 훨씬 비싼 값에 사들였다.",
            "돈을 댄 구매자가 누구인지는 아직 드러나지 않았다.");
    }
    if (ledgerKnown)
    {
        add("frontier/ledger", "지워진 발주 장부",
            "발주처 이름만 말끔히 지워진 장부에서 N-0/17 좌표, 전력 유출 주기, 교신 시각을 찾아냈다.",
            "누가 이름을 지우고 이 설비를 다시 돌렸는지는 아직 모른다.");
    }
    if (chapter.detailLedgerFound || (chapter.observedRecords & kDetailLedgerRecord))
    {
        add("frontier/detail-ledger", "상세 장부의 서명",
            "구매자를 추적할 수 있는 추가 단서와 서명 흔적을 확보했다.",
            "이 서명의 주인이 누구인지는 아직 밝혀지지 않았다.");
    }
    if (chapter.recordsCompared)
    {
        add("frontier/comparison", "하나로 모인 조각",
            "광산 좌표, 발전기 전력 유출, 운송대 교신 시각이 모두 N-0/17에서 겹쳤다. 멈춘 관문 둘레에 차례로 불빛이 들어오고 있다.",
            "관문은 열리지 않았는데 왜 외곽 설비가 깨어나고 있는지 아직 알 수 없다.");
        if (chapter.waterwayUnlocked)
        {
            add("frontier/waterway", "옛 수로의 진입로",
                "지도 속 다리는 사라졌지만, 카인이 기억하는 아래 수로 진입로 좌표를 확보했다.",
                "그 수로가 아직 무너지지 않고 남아 있는지는 직접 가 봐야 안다.");
        }
    }
    const auto &arc = story::StoryArc::Get().State();
    if (arc.returnBeaconPlaced)
    {
        add("act2/beacon", "수로 교각의 귀환 표식",
            "지도에서 지워진 다리 아래 강바닥에 귀환 표식을 고정했다. 왜곡된 표지 사이에서도 돌아올 선 하나는 잡았다.",
            "표식이 비추는 거리가 언제까지 같은 길로 이어질지는 장담할 수 없다.");
    }
    if (arc.surveySensorsInspected || arc.surveyStationInvestigated)
    {
        add("act2/survey", "폐측량소 · 오늘의 점검 기록",
            "외벽의 물리 센서는 이미 부서져 녹슬어 있었는데, 내부 단말에는 불과 몇 분 전 시각으로 '오늘의 정기 점검 완료'가 찍혀 있었다.",
            "센서가 고장 난 뒤에 누가, 혹은 무엇이 정상 점검 기록을 계속 찍어 내고 있는지 알 수 없다.");
    }
    if (arc.kainRetreatRevealed)
    {
        add("act2/kain", "옛 야영지의 점호 기록",
            "카인은 과거 실종 탐사대의 경비원이었고 철수 명령에 동료들을 남겨 두고 빠져나왔다고 고백했다. 삭아 내린 컵의 물에는 아직 김이 올라오고 있었다.",
            "벽 너머로 사라진 목소리가 살아 있던 사람이었는지, 남은 메아리였는지 카인 자신도 확신하지 못한다.");
    }
    if (arc.veilHypothesisFound || arc.observatoryDocsFound)
    {
        add("act2/veil", "봉쇄 중계실과 장막 가설",
            "고대 도식은 목적지가 아니라 바깥을 가려 두는 '장막'의 테두리를 그리고 있었다. 심연 관측국 최종 승인본에서는 '확대 가동 즉시 중단 권고'가 삭제되어 있었다.",
            "장막 너머의 현상이 정확히 무엇인지, 관측국이 왜 경고를 지우면서까지 출력을 밀어붙였는지는 아직 풀리지 않았다.");
    }
    if (arc.sideEmergencyGridReady)
    {
        add("act2/side-grid", "리아의 공동 비상 전력망",
            "리아와 함께 헤일로 07구역 주거선과 대피소 비상 모선을 직결해 두었다. 정전이 닥쳐도 대피소 조명과 안내등은 독립적으로 켜진다.",
            "");
    }
    if (arc.sideMissingBelongingsDelivered)
    {
        add("act2/side-belongings", "실종자 유류품 가족 전달",
            "카인이 보관하던 옛 탐사대원의 인식표와 수첩을 헤일로 유가족에게 직접 전했다. 사고사가 아닌 실종 기록으로 남겨 달라는 부탁을 받았다.",
            "");
    }
    if (arc.haloEvacuationComplete)
    {
        add("act3/evac", "헤일로 07구역 대피",
            "외곽 차단이 끝난 뒤에도 헤일로 07구역에 구획 균열이 번졌다. 대피로와 측면 통로 주민을 대피시키고 예비 전원을 연결했다.",
            "차단 설비에서 들린 중단 요청이 과거의 기록인지, 막 벌어지려던 경고였는지 알 수 없다.");
    }
    if (arc.missingExpeditionConfirmedAlive)
    {
        add("act3/survivors", "관문 N-0 내부의 생존자 3명",
            "윤서진·강도현·박민재 세 명을 직접 만나 새 표식, 현장 문답, 외부 계측기 공백의 세 가지로 생존을 확인했다.",
            "왜 같은 무전이 채널마다 '멈춰'와 '기다려'로 갈려 들렸는지, 나머지 실종자들은 어디에 있는지 아직 모른다.");
    }
    if (arc.sectorLossTriggered)
    {
        add("act4/sector-loss", "닫힌 핵심과 소실 구역",
            "탐사대원 3명을 인계하고 핵심 결합부 4곳을 폐쇄해 N-0 확대를 멈췄다. 직후 외부 제어소와 헤일로 동부 구역이 잘려 나갔고, 리아는 '여긴, 아직 빛이 있어'라는 마지막 수신을 남긴 채 실종됐다.",
            "소실 구역과 리아가 어디로 밀려났는지, 되돌릴 길이 있는지는 아무도 답하지 못한다.");
    }
    if (arc.nereusSignalReceived)
    {
        add("epilogue/nereus", "붕괴 후 17일 · 네레우스 수신",
            "다른 항성계 관문들에서도 장막 약화가 보고되는 가운데, 미확인 해양 행성 네레우스 방향에서 리아의 음성과 일치하는 새 신호가 수신됐다.",
            "송신 시각은 확인되지 않았다. 지금 살아 보낸 신호인지, 어딘가에 고여 있던 메아리인지 직접 확인해야 한다.");
    }
    if (arc.ch2SeraJoined)
    {
        add("ch2/brina", "해상 도시 브리나와 해저 중계선",
            "잠수 정비사 세라와 함께 끊어진 조수 발전 부표와 해저 케이블을 복구하다 에르마 헤일로 규격의 잔향 패킷과 수몰 관문 N-4의 좌표를 건져 올렸다.",
            "왜 다른 항성계 바다 밑에 에르마의 통신 규격이 가라앉아 있는지 아직 설명되지 않는다.");
    }
    if (arc.ch2HaloReefFound && !arc.ch2LampSerialChecked)
    {
        add("ch2/reef-signal", "수몰 암초의 발신음",
            "에르마에서 사라진 거리 위로 산호가 자라고 있다. 잔해 어딘가에서 휴대 조명의 발신음이 들린다.",
            arc.saga.bearings == 2 ? "두 신호선이 만나는 곳에서 조명의 일련번호를 확인하자."
                                   : "서로 직각에 가까운 두 방향에서 신호를 잡으면 발신 위치를 좁힐 수 있다.");
    }
    if (arc.ch2LampSerialChecked)
    {
        add("ch2/reef", "바다 밑의 헤일로 단면과 같은 번호의 조명",
            "대썰물 때 드러난 N-4 수몰 암초 위에 헤일로 동부 거리와 가로등이 칼로 자른 듯 놓여 있었고, 헤일로 대피소의 것과 일련번호가 완전히 똑같은 휴대 조명이 켜져 있었다.",
            arc.ch2OrinJoined ? "오린의 말로는 다른 관문도 아르카의 원점 관문에 연결돼 있다."
                               : "암초에 남은 기록관에게 이 조명에 관해 물어보자.");
    }
    if (arc.ch2ChannelChoice != story::NereusChannelChoice::None)
    {
        add("ch2/n4",
            arc.ch2ChannelChoice == story::NereusChannelChoice::CloseChannel ? "썰물의 선택 · 봉쇄된 채널"
                                                                             : "썰물의 선택 · 남겨 둔 미세 잔향",
            arc.ch2ChannelChoice == story::NereusChannelChoice::CloseChannel
                ? "브리나 시가지로 번지던 망각을 멈추기 위해 N-4 송신 채널을 완전히 차단했다. 브리나는 온전히 지켜졌고 리아의 주파수는 침묵했다."
                : "리아의 미세한 응답을 끊지 못한 채 최소 출력으로만 봉쇄했다. 브리나 외곽 부두에는 시간 오차가 남아 주민들이 내륙 철탑으로 이주했다.",
            arc.ch2OrinDefected ? "오린은 원점 관문 N-00의 좌표를 탈취해 중심 성계 아르카로 이탈했다."
                                 : "동쪽 격벽에서 오린의 움직임을 확인해야 한다.");
    }
    if (arc.ch3VeraJoined)
    {
        add("ch3/solis", "정지한 47척의 입항 기록",
            "멈춰 선 화물선 두 척의 항해록에 입항 시각이 모두 자정으로 찍혀 있었다. 승무원 명부는 비어 있었다. "
            "베라의 자료에 따르면 관문 60%에서 오차가 생겼다. 지금 항로를 닫으면 식민지 43곳은 반년 안에 식량이 바닥난다.",
            "관제관 베라가 무명지로 가는 길을 열어 줬다. 사라진 사람들도 헤일로처럼 다른 좌표에 겹쳐 있을까?");
    }
    if (arc.ch3ArchiveDecoded)
    {
        add("ch3/unnamed", "무명지 · 원점 기록고",
            "세 관문은 멀리 떨어진 좌표를 한자리에 겹쳐 항로를 고정한다. 바깥의 관측을 피하려던 선행 문명은 "
            "이곳에서 스스로 이름과 역사, 좌표를 지웠다. 성도 옆 항해 일지에 한 문장이 남아 있다. "
            "‘등대가 파도를 비추자 별이 관문을 열었다.’",
            arc.saga.glyphs == 4 ? "" : arc.ch2ChannelChoice == story::NereusChannelChoice::KeepEcho
                ? "N-4에서 돌아오는 잔향 때문에 마지막 문양부터 거꾸로 읽어야 한다."
                : "잔향이 사라졌다. 일지를 쓴 이의 발자취를 그대로 따라가자.");
    }
    if (arc.ch3AnchorVoiceTriggered)
    {
        add("ch3/anchor", "전망대의 목소리 · 닫히는 원",
            "N-00 기준점 동기화 단말에 광산 돌벽의 관측자 문양이 떠올랐고, 무의식중에 내뱉은 내 첫 마디가 역방향 시간 파동을 타고 과거 에르마 전망대로 방출됐다.",
            "처음 에르마에서 들었던 그 목소리의 출처가 마침내 하나로 닫혔다.");
    }
    if (arc.sagaEnding != story::SagaEnding::None)
    {
        const std::string title = std::string("최종 결말 · ") + story::StoryArc::EndingTitle(arc.sagaEnding);
        add("ch3/ending", title.c_str(),
            arc.sagaEnding == story::SagaEnding::SilentRoutes
                ? "원점 관문 N-00의 영구 차단 스위치를 내려 은하 관문망을 닫고 장막을 강제 복원했다. 행성들은 고립되었지만 각자의 땅에서 살아남았다."
            : arc.sagaEnding == story::SagaEnding::OpenRecord
                ? "항로청 기밀과 장막의 진실을 은하 전역에 송출하고 관문 출력을 최소 안전선으로 분산 제한했다. 혼란 속에서도 인류는 진실을 감당하기로 했다."
            : arc.sagaEnding == story::SagaEnding::NamelessAnchor
                ? "스스로 N-00의 영구 기준점이 되어 장막과 모든 도시를 지켰다. 대신 나의 이름과 기억은 세계의 모든 기록에서 조용히 지워졌다."
                : "오린의 제안을 받아들여 N-00 차폐를 해제하고 경계 너머의 현상과 동조했다. 솔리스와 브리나, 헤일로의 하늘이 새벽빛 속에 겹쳐졌다.",
            "");
    }
    if (arc.personalKainRollCallDone)
    {
        add("personal/kain", "카인 개인 의뢰 · 지워진 점호부",
            "생존자 3명의 증언을 바탕으로 옛 탐사대원 4명의 마지막 좌표를 정식 기록에 올렸다. 카인은 사고사 처리된 동료들의 이름을 끝까지 되찾았다.",
            "");
    }
    if (arc.personalSeraLighthouseDone)
    {
        add("personal/sera", "세라 개인 의뢰 · 가라앉은 신호등",
            "5년 전 수몰된 오빠의 등대선 조타실에서 아직 따뜻한 항해 일지를 확인했다. 세라는 건져 올릴 것과 바다에 남겨 둘 것을 스스로 정리했다.",
            "");
    }
    if (arc.personalOrinFootnotesDone)
    {
        add("personal/orin", "오린 개인 의뢰 · 삭제된 각주",
            "관측국이 지워 버린 장막 연구 기록 3편을 복원했다. 장막이 보호막인 동시에 가림막이라는 오린의 신념이 어떻게 굳어졌는지 확인했다.",
            "");
    }
    if (arc.personalVera47ShipsDone)
    {
        add("personal/vera", "베라 개인 의뢰 · 도착하지 않은 47척",
            "관제 명부에서 삭제되었던 47척 화물선 선원들의 항적과 가족 명부를 정리해 베라와 함께 처리 방향을 확정했다.",
            "");
    }
    return records;
}
} // namespace tutorial
