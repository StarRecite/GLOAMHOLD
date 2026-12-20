struct AttackAnimationEditorSnapshot
{
	PlayerActionTuning Action{};
	AnimationTuning Animation{};
	AudioTuning Audio{};
	SwordImpactShake::Tuning SwordShake{};
};

struct AttackAnimationEditorState
{
	bool Initialized = false;
	bool DrawnThisFrame = false;
	bool Dirty = false;
	bool UsingA = false;
	bool Playing = true;
	bool LoopWhole = true;
	bool LoopSegment = false;
	bool ShowLegSupport = false;
	int SelectedAttack = 0;
	int SelectedSegment = 0;
	int Mode = 0;
	int PreviewSpeedIndex = 2;
	float PreviewElapsedSec = 0.0f;
	float SpecifiedReleaseSec = 0.60f;
	float PreviewReleaseSec = 0.60f;
	AttackAnimationEditorSnapshot A{};
	AttackAnimationEditorSnapshot B{};
	AttackAnimationEditorSnapshot EditBefore{};
	bool EditingItem = false;
	std::vector<AttackAnimationEditorSnapshot> Undo;
	std::vector<AttackAnimationEditorSnapshot> Redo;
};

AttackAnimationEditorState g_AttackAnimationEditor;

AttackAnimationEditorSnapshot CaptureAttackAnimationEditorSnapshot()
{
	return { GameTuning::Action(), GameTuning::Animation(), GameTuning::Audio(), SwordImpactShake::Settings() };
}

void ApplyAttackAnimationEditorSnapshot(const AttackAnimationEditorSnapshot& snapshot)
{
	GameTuning::Action() = snapshot.Action;
	GameTuning::Animation() = snapshot.Animation;
	GameTuning::Audio() = snapshot.Audio;
	SwordImpactShake::Settings() = snapshot.SwordShake;
}

void PushAttackAnimationEditorUndo(const AttackAnimationEditorSnapshot& before)
{
	auto& editor = g_AttackAnimationEditor;
	editor.Undo.push_back(before);
	if (editor.Undo.size() > 64) editor.Undo.erase(editor.Undo.begin());
	editor.Redo.clear();
	editor.Dirty = true;
}

bool DrawAttackEditorFloat(
	const char* label,
	float& value,
	float speed,
	float minimum,
	float maximum,
	const char* format,
	const char* help)
{
	auto& editor = g_AttackAnimationEditor;
	const AttackAnimationEditorSnapshot before = CaptureAttackAnimationEditorSnapshot();
	ImGui::SetNextItemWidth(220.0f);
	const bool changed = ImGui::DragFloat(label, &value, speed, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
	if (ImGui::IsItemActivated())
	{
		editor.EditBefore = before;
		editor.EditingItem = true;
	}
	if (changed) editor.Dirty = true;
	if (ImGui::IsItemDeactivatedAfterEdit() && editor.EditingItem)
	{
		PushAttackAnimationEditorUndo(editor.EditBefore);
		editor.EditingItem = false;
	}
	if (ImGui::IsItemHovered() && help && help[0] != '\0')
	{
		ImGui::BeginTooltip();
		ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
		ImGui::TextWrapped("%s", help);
		ImGui::PopTextWrapPos();
		ImGui::EndTooltip();
	}
	value = std::clamp(value, minimum, maximum);
	return changed;
}

int AttackEditorStep(int selectedAttack)
{
	return selectedAttack == 1 ? 2 : selectedAttack == 2 ? 3 : 1;
}

bool AttackEditorCharged(int selectedAttack)
{
	return selectedAttack == 3;
}

AnimationPhaseTuning& AttackEditorPhase(int selectedAttack)
{
	AnimationTuning& animation = GameTuning::Animation();
	return selectedAttack == 1 ? animation.Attack2Phase :
		selectedAttack == 2 ? animation.Attack3Phase : animation.Attack1Phase;
}

AttackHitboxTuning& AttackEditorHitbox(int selectedAttack)
{
	PlayerActionTuning& action = GameTuning::Action();
	return selectedAttack == 1 ? action.Attack2Hitbox :
		selectedAttack == 2 ? action.Attack3Hitbox : action.Attack1Hitbox;
}

AttackResponseTuning& AttackEditorResponse(int selectedAttack)
{
	return GameTuning::Action().Response[std::clamp(selectedAttack, 0, 3)];
}

void GetAttackEditorMaximumDurations(int selectedAttack, float* durations, int& count)
{
	const PlayerActionTuning& action = GameTuning::Action();
	if (selectedAttack == 3)
	{
		count = 4;
		durations[0] = (std::max)(action.Attack1RaiseSec, 0.001f);
		durations[1] = (std::max)(action.Attack1ChargeSec - action.Attack1RaiseSec, 0.001f);
		durations[2] = (std::max)(action.AttackActiveSec, 0.001f);
		durations[3] = (std::max)(action.AttackRecoverySec, 0.001f);
		return;
	}
	count = 3;
	durations[0] = selectedAttack == 1 ? action.Attack2AnticipationSec :
		selectedAttack == 2 ? action.Attack3AnticipationSec : action.Attack1RaiseSec;
	durations[1] = selectedAttack == 1 ? action.Attack2ActiveSec :
		selectedAttack == 2 ? action.Attack3ActiveSec : action.AttackActiveSec;
	durations[2] = selectedAttack == 1 ? action.Attack2RecoverySec :
		selectedAttack == 2 ? action.Attack3RecoverySec : action.AttackRecoverySec;
	for (int i = 0; i < count; ++i) durations[i] = (std::max)(durations[i], 0.001f);
}

void GetAttackEditorPreviewDurations(int selectedAttack, float releaseSec, float* durations, int& count)
{
	GetAttackEditorMaximumDurations(selectedAttack, durations, count);
	const Player* player = FindDebugPlayer();
	const int step = AttackEditorStep(selectedAttack);
	const bool charged = AttackEditorCharged(selectedAttack);
	const float startup = player ? player->GetAttackPreviewStartupSeconds(step, charged, releaseSec) :
		charged ? releaseSec : durations[0];
	if (player)
	{
		durations[count - 2] = player->GetEffectiveAttackSwingSeconds(step);
		durations[count - 1] = player->GetAttackPreviewRecoverySeconds(step, charged, releaseSec);
	}
	const float raiseSec = charged && player ? player->GetAttackPreviewRaiseSeconds() : durations[0];
	durations[0] = charged ? (std::min)(raiseSec, (std::max)(startup, 0.001f)) : startup;
	if (charged) durations[1] = (std::max)(startup - raiseSec, 0.0f);
}

float SumAttackEditorDurations(const float* durations, int count)
{
	float total = 0.0f;
	for (int i = 0; i < count; ++i) total += (std::max)(durations[i], 0.0f);
	return (std::max)(total, 0.001f);
}

void GetAttackEditorSegmentBounds(
	int selectedAttack,
	int selectedSegment,
	float releaseSec,
	float& startSec,
	float& endSec)
{
	float durations[4]{};
	int count = 0;
	GetAttackEditorPreviewDurations(selectedAttack, releaseSec, durations, count);
	selectedSegment = std::clamp(selectedSegment, 0, count - 1);
	startSec = 0.0f;
	for (int i = 0; i < selectedSegment; ++i) startSec += durations[i];
	endSec = startSec + durations[selectedSegment];
}

void DrawAttackEditorTimelineTracks(int selectedAttack, float releaseSec, float currentSec)
{
	float durations[4]{};
	int count = 0;
	GetAttackEditorPreviewDurations(selectedAttack, releaseSec, durations, count);
	const float totalSec = SumAttackEditorDurations(durations, count);
	const float activeStartSec = count == 4 ? durations[0] + durations[1] : durations[0];
	const float activeSec = count == 4 ? durations[2] : durations[1];
	const float recoveryStartSec = activeStartSec + activeSec;
	const AttackHitboxTuning& hitbox = AttackEditorHitbox(selectedAttack);
	const AttackResponseTuning& response = AttackEditorResponse(selectedAttack);
	const PlayerActionTuning& action = GameTuning::Action();
	const int step = AttackEditorStep(selectedAttack);
	const bool charged = AttackEditorCharged(selectedAttack);
	const float comboOpen = step == 2 ? action.Combo2InputStartRate : action.ComboInputStartRate;
	const float comboClose = step == 2 ? action.Combo2InputEndRate : action.ComboInputEndRate;
	const Player* player = FindDebugPlayer();

	const ImVec2 p = ImGui::GetCursorScreenPos();
	const float width = (std::max)(ImGui::GetContentRegionAvail().x, 360.0f);
	const float labelWidth = 92.0f;
	const float trackX = p.x + labelWidth;
	const float trackWidth = (std::max)(width - labelWidth, 200.0f);
	const float rowHeight = 22.0f;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	auto xAt = [&](float seconds) { return trackX + trackWidth * std::clamp(seconds / totalSec, 0.0f, 1.0f); };
	auto track = [&](int row, const char* label, float beginSec, float endSec, ImU32 color)
	{
		const float y = p.y + row * rowHeight;
		draw->AddText(ImVec2(p.x, y + 3.0f), IM_COL32(225, 225, 225, 255), label);
		draw->AddRectFilled(ImVec2(trackX, y + 3.0f), ImVec2(trackX + trackWidth, y + 17.0f), IM_COL32(40, 43, 50, 230), 2.0f);
		if (endSec > beginSec)
			draw->AddRectFilled(ImVec2(xAt(beginSec), y + 3.0f), ImVec2(xAt(endSec), y + 17.0f), color, 2.0f);
	};
	track(0, "動作", 0.0f, totalSec, IM_COL32(90, 105, 135, 235));
	float hitBeginSec = activeStartSec + activeSec * hitbox.WindowStart;
	float hitEndSec = activeStartSec + activeSec * hitbox.WindowEnd;
	if (player) player->GetAttackPreviewHitWindowSeconds(step, charged, releaseSec, hitBeginSec, hitEndSec);
	track(1, "攻撃判定", hitBeginSec, hitEndSec, IM_COL32(220, 70, 55, 245));
	if (PlayerCombo::NextAttack(step) != 0)
		track(2, "次段受付", player ? player->GetAttackPreviewEventSeconds(step, charged, releaseSec, comboOpen) : totalSec * comboOpen,
			player ? player->GetAttackPreviewEventSeconds(step, charged, releaseSec, comboClose) : totalSec * comboClose,
			IM_COL32(70, 195, 105, 245));
	else
		track(2, "次段なし", 0.0f, 0.0f, 0);
	track(3, "回避可能", recoveryStartSec + (totalSec - recoveryStartSec) * response.DodgeRecoveryOpen,
		totalSec, IM_COL32(70, 185, 210, 245));
	track(4, "移動可能", recoveryStartSec + (totalSec - recoveryStartSec) * response.MoveRecoveryOpen,
		totalSec, IM_COL32(195, 165, 85, 245));
	const float markerX = xAt(currentSec);
	draw->AddLine(ImVec2(markerX, p.y - 3.0f), ImVec2(markerX, p.y + rowHeight * 5.0f),
		IM_COL32(255, 245, 190, 255), 2.0f);
	ImGui::Dummy(ImVec2(width, rowHeight * 5.0f + 4.0f));
	ImGui::TextDisabled("横軸：速度調整後のゲーム側経過時間。FBX時刻と実測入力時間は下の状態表示で分けて表示します。");
}

void ApplyAttackEditorPoseBoundary(int selectedAttack, int selectedSegment, bool setStart, float normalized)
{
	auto& editor = g_AttackAnimationEditor;
	AnimationTuning& animation = GameTuning::Animation();
	AnimationPhaseTuning& phase = AttackEditorPhase(selectedAttack);
	const AttackAnimationEditorSnapshot before = CaptureAttackAnimationEditorSnapshot();
	normalized = std::clamp(normalized, 0.001f, 0.999f);
	bool applied = false;
	const bool drawback = animation.ChargeDrawbackEnabled >= 0.5f && GameTuning::Player().UseTemporaryPlayerModel < 1.5f;
	if (selectedAttack == 3)
	{
		if ((!setStart && selectedSegment == 0) || (setStart && selectedSegment == 1))
		{
			animation.Attack1RaiseEndNormalizedTime = std::clamp(normalized, 0.001f, phase.AEnd - 0.001f);
			applied = true;
		}
		else if ((!setStart && selectedSegment == 1) || (setStart && selectedSegment == 2))
		{
			if (drawback) animation.Attack1RaiseEndNormalizedTime = std::clamp(normalized, 0.001f, phase.AEnd - 0.001f);
			else phase.AEnd = std::clamp(normalized, animation.Attack1RaiseEndNormalizedTime + 0.001f, phase.BEnd - 0.001f);
			applied = true;
		}
		else if ((!setStart && selectedSegment == 2) || (setStart && selectedSegment == 3))
		{
			phase.BEnd = std::clamp(normalized, phase.AEnd + 0.001f, 0.999f);
			applied = true;
		}
	}
	else
	{
		if ((!setStart && selectedSegment == 0) || (setStart && selectedSegment == 1))
		{
			if (selectedAttack == 0 && drawback) animation.Attack1RaiseEndNormalizedTime = std::clamp(normalized, 0.001f, phase.AEnd - 0.001f);
			else phase.AEnd = std::clamp(normalized, 0.001f, phase.BEnd - 0.001f);
			applied = true;
		}
		else if ((!setStart && selectedSegment == 1) || (setStart && selectedSegment == 2))
		{
			phase.BEnd = std::clamp(normalized, phase.AEnd + 0.001f, 0.999f);
			applied = true;
		}
	}
	if (applied)
	{
		PushAttackAnimationEditorUndo(before);
		editor.Dirty = true;
	}
}

void PrepareAttackAnimationEditorFrame()
{
	g_AttackAnimationEditor.DrawnThisFrame = false;
}

void FinalizeAttackAnimationEditorFrame(Player* player)
{
	if (!g_AttackAnimationEditor.DrawnThisFrame && player && player->IsAttackAnimationPreviewEnabled())
		player->SetAttackAnimationPreview(false);
}

void ShutdownAttackAnimationEditor()
{
	if (Player* player = FindDebugPlayer()) player->SetAttackAnimationPreview(false);
	g_AttackAnimationEditor = {};
}

void DrawAttackAnimationEditor()
{
	auto& editor = g_AttackAnimationEditor;
	editor.DrawnThisFrame = true;
	Player* player = FindDebugPlayer();
	if (!editor.Initialized)
	{
		editor.A = CaptureAttackAnimationEditorSnapshot();
		editor.B = editor.A;
		editor.SpecifiedReleaseSec = std::clamp(GameTuning::Action().Attack1RaiseSec + 0.35f,
			0.001f, GameTuning::Action().Attack1ChargeSec);
		editor.PreviewReleaseSec = editor.SpecifiedReleaseSec;
		editor.Initialized = true;
	}

	ImGui::SeparatorText("攻撃アニメーション調整");
	const char* attackNames[] = { "通常攻撃1（1段目）", "通常攻撃2（3段目）", "通常攻撃3（2段目）", "溜め攻撃（1段目）" };
	const int previousAttack = editor.SelectedAttack;
	ImGui::SetNextItemWidth(190.0f);
	ImGui::Combo("対象", &editor.SelectedAttack, attackNames, IM_ARRAYSIZE(attackNames));
	if (editor.SelectedAttack != previousAttack)
	{
		editor.SelectedSegment = 0;
		editor.PreviewElapsedSec = 0.0f;
	}
	ImGui::SameLine();
	ImGui::RadioButton("動きの確認", &editor.Mode, 0);
	ImGui::SameLine();
	ImGui::RadioButton("実入力テスト", &editor.Mode, 1);

	ImGui::TextColored(editor.Dirty ? ImVec4(1.0f, 0.75f, 0.25f, 1.0f) : ImVec4(0.55f, 0.9f, 0.55f, 1.0f),
		editor.Dirty ? "状態：未保存 / Previewは即時反映 / 実入力は攻撃中の編集をロック" : "状態：保存済み / 現在値を使用");
	if (!player) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "プレイヤーが見つからないためプレビューできません。");

	if (editor.SelectedAttack == 3)
	{
		ImGui::SeparatorText("溜め解除条件（確認専用）");
		ImGui::SetNextItemWidth(220.0f);
		ImGui::DragFloat("指定解除時間", &editor.SpecifiedReleaseSec, 0.01f, 0.001f,
			(std::max)(GameTuning::Action().Attack1ChargeSec, 0.001f), "%.3f sec", ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::TextWrapped("右クリックを離す確認条件だけを変更します。最大溜め時間や威力設定には保存されません。");
			ImGui::EndTooltip();
		}
		if (ImGui::Button("短押しを確認"))
		{
			editor.PreviewReleaseSec = 1.0f / 60.0f;
			editor.PreviewElapsedSec = 0.0f;
			editor.Playing = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("指定時間で離す"))
		{
			editor.PreviewReleaseSec = editor.SpecifiedReleaseSec;
			editor.PreviewElapsedSec = 0.0f;
			editor.Playing = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("最大溜めを確認"))
		{
			editor.PreviewReleaseSec = GameTuning::Action().Attack1ChargeSec;
			editor.PreviewElapsedSec = 0.0f;
			editor.Playing = true;
		}
		ImGui::Text("今回の解除条件：%.3f秒（入力開始から計測）", editor.PreviewReleaseSec);
	}
	else
	{
		editor.PreviewReleaseSec = GameTuning::Action().Attack1RaiseSec;
	}

	float previewDurations[4]{};
	int segmentCount = 0;
	GetAttackEditorPreviewDurations(editor.SelectedAttack, editor.PreviewReleaseSec, previewDurations, segmentCount);
	editor.SelectedSegment = std::clamp(editor.SelectedSegment, 0, segmentCount - 1);
	const float previewTotalSec = SumAttackEditorDurations(previewDurations, segmentCount);
	const float previewSpeeds[] = { 0.25f, 0.50f, 1.0f };
	const char* previewSpeedNames[] = { "0.25倍", "0.5倍", "1倍" };
	if (editor.Mode == 0 && editor.Playing && player)
	{
		editor.PreviewElapsedSec += ImGui::GetIO().DeltaTime * previewSpeeds[editor.PreviewSpeedIndex];
		float segmentStart = 0.0f;
		float segmentEnd = previewTotalSec;
		GetAttackEditorSegmentBounds(editor.SelectedAttack, editor.SelectedSegment,
			editor.PreviewReleaseSec, segmentStart, segmentEnd);
		if (editor.LoopSegment && segmentEnd > segmentStart + 0.0001f && editor.PreviewElapsedSec > segmentEnd)
			editor.PreviewElapsedSec = segmentStart + std::fmod(editor.PreviewElapsedSec - segmentStart, segmentEnd - segmentStart);
		else if (editor.PreviewElapsedSec > previewTotalSec)
			editor.PreviewElapsedSec = editor.LoopWhole ? std::fmod(editor.PreviewElapsedSec, previewTotalSec) : previewTotalSec;
	}
	editor.PreviewElapsedSec = std::clamp(editor.PreviewElapsedSec, 0.0f, previewTotalSec);

	ImGui::SeparatorText("再生操作");
	if (ImGui::Button(editor.Playing ? "一時停止" : "再生")) editor.Playing = !editor.Playing;
	ImGui::SameLine();
	if (ImGui::Button("最初から")) editor.PreviewElapsedSec = 0.0f;
	ImGui::SameLine();
	if (ImGui::Button("1/60秒戻す")) editor.PreviewElapsedSec = (std::max)(0.0f, editor.PreviewElapsedSec - 1.0f / 60.0f);
	ImGui::SameLine();
	if (ImGui::Button("1/60秒進める")) editor.PreviewElapsedSec = (std::min)(previewTotalSec, editor.PreviewElapsedSec + 1.0f / 60.0f);
	ImGui::Checkbox("攻撃全体を反復", &editor.LoopWhole);
	ImGui::SameLine();
	if (ImGui::Checkbox("選択区間を反復", &editor.LoopSegment) && editor.LoopSegment) editor.LoopWhole = false;
	if (editor.LoopWhole) editor.LoopSegment = false;
	ImGui::SameLine();
	ImGui::SetNextItemWidth(100.0f);
	ImGui::Combo("確認用速度", &editor.PreviewSpeedIndex, previewSpeedNames, IM_ARRAYSIZE(previewSpeedNames));
	if (editor.PreviewSpeedIndex != 2)
		ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "確認用スロー再生中：この倍率は保存されません。");
	ImGui::SetNextItemWidth(-1.0f);
	ImGui::SliderFloat("ゲーム側経過時間", &editor.PreviewElapsedSec, 0.0f, previewTotalSec, "%.3f sec", ImGuiSliderFlags_AlwaysClamp);
	const char* normalSegments[] = { "振り上げ", "振り抜き", "戻り動作" };
	const char* chargeSegments[] = { "振り上げ", "溜め姿勢／引き込み", "振り抜き", "戻り動作" };
	int currentSegment = 0;
	float accumulatedSec = previewDurations[0];
	while (currentSegment + 1 < segmentCount && editor.PreviewElapsedSec > accumulatedSec)
	{
		++currentSegment;
		accumulatedSec += previewDurations[currentSegment];
	}
	DrawSegmentedTimeline(
		"動作区間（速度調整後のゲーム側時間）",
		editor.SelectedAttack == 3 ? chargeSegments : normalSegments,
		previewDurations,
		segmentCount,
		editor.PreviewElapsedSec / previewTotalSec,
		currentSegment);
	DrawAttackEditorTimelineTracks(editor.SelectedAttack, editor.PreviewReleaseSec, editor.PreviewElapsedSec);

	ImGui::SeparatorText("区間選択と所要時間");
	ImGui::SetNextItemWidth(210.0f);
	ImGui::Combo("選択中", &editor.SelectedSegment,
		editor.SelectedAttack == 3 ? chargeSegments : normalSegments, segmentCount);

	const bool gameplayAttackRunning = player && IsAttackDebugState(player->GetActionState());
	const bool editLocked = editor.UsingA || (editor.Mode == 1 && gameplayAttackRunning);
	if (editLocked) ImGui::BeginDisabled();
	PlayerActionTuning& action = GameTuning::Action();
	if (editor.SelectedAttack == 3)
	{
		AnimationTuning& charge = GameTuning::Animation();
		ImGui::SeparatorText("溜め姿勢の引き込み");
		DrawAttackEditorFloat("引き込みの強さ", charge.ChargeDrawbackStrength,0.01f,0.0f,1.5f,"%.2f 倍",
			"高い構えを維持し、肩・上腕・肘の回転で小さく後ろ下方へ引きます。0で姿勢Aの保持です。");
		DrawAttackEditorFloat("引き込みの進み方", charge.ChargeDrawbackCurve,0.02f,0.5f,3.0f,"%.2f",
			"大きい値ほど後半に力を込めます。最大溜め時間・ダメージ用溜め率は変わりません。");
		DrawAttackEditorFloat("振り下ろしへの接続時間", charge.ChargeDrawbackReleaseSec,0.002f,0.001f,
			(std::max)(0.001f,(std::min)(0.11f,action.AttackActiveSec*0.5f)),"%.3f sec",
			"解除した姿勢の補正を振り始めに解消する時間。待ち時間を追加せず、振りと同時に進みます。");
		ImGui::TextDisabled("腕上げ・振りの秒数は区間選択で調整。最大溜めは合計 %.3f秒。",action.Attack1ChargeSec);
	}
	float* duration = nullptr;
	if (editor.SelectedAttack == 0 || editor.SelectedAttack == 3)
	{
		auto& body=GameTuning::Animation();
		ImGui::SeparatorText("攻撃1と溜め攻撃の姿勢と踏み込み");
		DrawAttackEditorFloat("振り上げの減速開始位置",body.Attack1RaiseDecelStart,0.01f,0.50f,0.90f,"%.2f（振り上げ中の割合）","この位置から終端まで、速度の低下を滑らかに追加します。振り上げ時間と入力受付は維持します。");
		DrawAttackEditorFloat("振り上げ終盤の減速の強さ",body.Attack1RaiseDecelStrength,0.005f,0.0f,0.15f,"%.3f","既存の弱い減速への追加量。0で今回変更前。速度の積分から位置を決め、終端速度をゼロにはしません。");
		if(player && player->UsesAttack1FullBody())
		{
			float beginRate,endRate;player->GetAttack1RaiseProgress(body.Attack1RaiseDecelStart,&beginRate);player->GetAttack1RaiseProgress(1,&endRate);
			ImGui::Text("振り上げ %.3f秒 / 現在の再生倍率 %.3f倍",action.Attack1RaiseSec,player->GetAttack1RaisePlaybackRate());
			ImGui::Text("終盤の速度：減速開始時の %.1f%% / 開始 %.3f秒",100*endRate/beginRate,body.Attack1RaiseDecelStart*action.Attack1RaiseSec);
		}
		if(ImGui::TreeNode("胴体と踏み込みの詳細"))
		{
		DrawAttackEditorFloat("溜め中の胴体ひねり",body.Attack1ChargeTwistDeg,0.1f,0,12,"%.1f 度","背骨へ分配する合計量です。腕の引き込みと同じ進行率で増えます。");
		DrawAttackEditorFloat("振りの逆ひねり",body.Attack1ReleaseTwistDeg,0.1f,0,10,"%.1f 度","最大溜め時の量です。短押しは60%で、腰が胸より少し先行します。");
		DrawAttackEditorFloat("ひねり解放の位置",body.Attack1TwistReleaseRate,0.01f,0.25f,0.85f,"%.2f（振り中の割合）","振り時間に対する割合。待ち時間や振り全体の時間は増えません。");
		DrawAttackEditorFloat("踏み込みの開始",body.Attack1StepStartRate,0.01f,0,0.25f,"%.2f（振り中の割合）","旧モデルで本体の前進が始まる時点です。");
		DrawAttackEditorFloat("踏み込みの終了",body.Attack1StepPlantRate,0.01f,(std::max)(0.35f,body.Attack1StepStartRate+0.1f),0.85f,"%.2f（振り中の割合）","旧モデルで本体の前進が終わる時点です。");
		ImGui::TreePop();
		}
		ImGui::Checkbox("股関節・膝・足を表示",&editor.ShowLegSupport);
		if (player && !player->UsesAttack1FullBody()) ImGui::TextDisabled("胴体補正と踏み込み時間の調整は旧モデル専用です。");
	}
	float holdDuration = action.Attack1ChargeSec - action.Attack1RaiseSec;
	if (editor.SelectedAttack == 0)
		duration = editor.SelectedSegment == 0 ? &action.Attack1RaiseSec : editor.SelectedSegment == 1 ? &action.AttackActiveSec : &action.AttackRecoverySec;
	else if (editor.SelectedAttack == 1)
		duration = editor.SelectedSegment == 0 ? &action.Attack2AnticipationSec : editor.SelectedSegment == 1 ? &action.Attack2ActiveSec : &action.Attack2RecoverySec;
	else if (editor.SelectedAttack == 2)
		duration = editor.SelectedSegment == 0 ? &action.Attack3AnticipationSec : editor.SelectedSegment == 1 ? &action.Attack3ActiveSec : &action.Attack3RecoverySec;
	else if (editor.SelectedSegment == 0) duration = &action.Attack1RaiseSec;
	else if (editor.SelectedSegment == 2) duration = &action.AttackActiveSec;
	else if (editor.SelectedSegment == 3) duration = &action.AttackRecoverySec;

	if (editor.SelectedAttack == 3 && editor.SelectedSegment == 1)
	{
		ImGui::Text("溜め姿勢／引き込みの時間：%.3f sec（最大溜め − 腕上げ）",holdDuration);
		ImGui::TextDisabled("見た目の調整で最大溜め時間が変わらないよう、この値は自動計算です。");
	}
	else if (duration)
	{
		const char* durationLabel = editor.SelectedSegment == 0 ? "振り上げの時間" :
			editor.SelectedSegment == segmentCount - 1 ? "戻り動作の時間" : "振り抜きの時間";
		const char* help = editor.SelectedSegment == 0
			? "短くすると攻撃前の姿勢変化が速くなります。区間終端Poseと判定窓は維持します。"
			: editor.SelectedSegment == (segmentCount - 1)
			? "短くすると攻撃後に操作へ戻るまでが早くなります。回避・次段受付位置も確認してください。"
			: "短くすると振り抜きが速くなります。攻撃判定はこの区間内の割合で追従します。";
		const float maximum = duration == &action.Attack1RaiseSec ? (std::max)(0.01f,action.Attack1ChargeSec-0.001f) : 3.0f;
		DrawAttackEditorFloat(durationLabel, *duration, 0.005f, 0.01f, maximum, "%.3f sec", help);
	}
	action.Attack1RaiseSec = (std::min)(action.Attack1RaiseSec,(std::max)(0.01f,action.Attack1ChargeSec-0.001f));
	action.Attack1ChargeThresholdSec = (std::min)(action.Attack1ChargeThresholdSec, action.Attack1ChargeSec - 0.001f);

	AnimationPhaseTuning& phase = AttackEditorPhase(editor.SelectedAttack);
	const bool drawbackMode = player && player->UsesChargeDrawback();
	const float raisePose = GameTuning::Animation().Attack1RaiseEndNormalizedTime;
	const float normalA = editor.SelectedAttack==0 && drawbackMode ? raisePose : phase.AEnd;
	const float rangesNormal[] = { normalA, phase.BEnd - normalA, 1.0f - phase.BEnd };
	const float rangesCharge[] = {
		raisePose,
		drawbackMode ? 0.0f : phase.AEnd - raisePose,
		phase.BEnd - (drawbackMode ? raisePose : phase.AEnd),
		1.0f - phase.BEnd };
	const float range = editor.SelectedAttack == 3 ? rangesCharge[editor.SelectedSegment] : rangesNormal[editor.SelectedSegment];
	const float selectedDuration = editor.SelectedAttack == 3 && editor.SelectedSegment == 1
		? holdDuration : duration ? *duration : 0.001f;
	const float clipDuration = player ? player->GetAnimationDurationSeconds() : 0.0f;
	const float averageMultiplier = selectedDuration > 0.0001f ? clipDuration * range / selectedDuration : 0.0f;
	ImGui::Text("元FBX区間：%.3f（正規化） / 平均再生倍率：%.3f倍", range, averageMultiplier);
	ImGui::TextDisabled("既存の緩急カーブは維持されるため、表示倍率は区間全体の平均値です。");
	if (player)
	{
		const bool canSetStart = editor.SelectedSegment > 0;
		const bool canSetEnd = editor.SelectedSegment + 1 < segmentCount;
		if (!canSetStart) ImGui::BeginDisabled();
		if (ImGui::Button("現在の姿勢を区間開始に設定"))
			ApplyAttackEditorPoseBoundary(editor.SelectedAttack, editor.SelectedSegment, true, player->GetAnimationNormalizedTime());
		if (!canSetStart) ImGui::EndDisabled();
		ImGui::SameLine();
		if (!canSetEnd) ImGui::BeginDisabled();
		if (ImGui::Button("現在の姿勢を区間終了に設定"))
			ApplyAttackEditorPoseBoundary(editor.SelectedAttack, editor.SelectedSegment, false, player->GetAnimationNormalizedTime());
		if (!canSetEnd) ImGui::EndDisabled();
	}
	if (editLocked) ImGui::EndDisabled();
	if (editor.UsingA) ImGui::TextDisabled("Aは変更前の読み取り専用です。Bへ戻すと編集できます。");
	if (editor.Mode == 1 && gameplayAttackRunning) ImGui::TextDisabled("実入力の攻撃中は設定を固定しています。攻撃終了後に編集してください。");

	if (ImGui::TreeNode("詳細設定：境界・速度カーブ・受付"))
	{
		if (!editLocked)
		{
			if (editor.SelectedAttack == 3)
			{
				const auto before = CaptureAttackAnimationEditorSnapshot();
				bool enabled = GameTuning::Animation().ChargeDrawbackEnabled >= 0.5f;
				if (ImGui::Checkbox("溜め専用の引き込みを使用",&enabled))
				{
					GameTuning::Animation().ChargeDrawbackEnabled = enabled ? 1.0f : 0.0f;
					PushAttackAnimationEditorUndo(before);
				}
				DrawAttackEditorFloat("振り上げ終端（FBX正規化）", GameTuning::Animation().Attack1RaiseEndNormalizedTime,
					0.002f, 0.001f, phase.AEnd - 0.001f, "%.3f", "振り上げから溜め姿勢／引き込みへ移るPose境界です。最大溜め秒数とは別です。");
			}
			if (editor.SelectedAttack == 0 || editor.SelectedAttack == 3)
			{
				const auto before=CaptureAttackAnimationEditorSnapshot();
				bool body=GameTuning::Animation().Attack1FullBodyEnabled>=0.5f;
				if (ImGui::Checkbox("旧モデルのAttack1の胴体補正と再生設定を使用",&body))
				{ GameTuning::Animation().Attack1FullBodyEnabled=body?1.0f:0.0f; PushAttackAnimationEditorUndo(before); }
			}
			if (editor.SelectedAttack == 0 && drawbackMode)
				DrawAttackEditorFloat("構えの姿勢（溜め攻撃と共通）", GameTuning::Animation().Attack1RaiseEndNormalizedTime,
					0.002f, 0.001f, phase.AEnd - 0.001f, "%.3f", "短押しと長押しで同じ構えを使います。");
			DrawAttackEditorFloat((editor.SelectedAttack == 0 || editor.SelectedAttack == 3) && drawbackMode ? "振りの判定基準（FBX正規化）" : editor.SelectedAttack == 3 ? "溜め姿勢終端（FBX正規化）" : "振り上げ終端（FBX正規化）",
				phase.AEnd, 0.002f, 0.01f, 0.97f, "%.3f", "引き込み使用時の1段目は攻撃判定の基準位置です。構え姿勢とゲーム側の秒数とは別です。");
			DrawAttackEditorFloat("振り抜き終端（FBX正規化）", phase.BEnd, 0.002f, phase.AEnd + 0.01f, 0.99f, "%.3f", "見た目の振り抜きと戻り動作の境界です。");
			phase.AEnd = std::clamp(phase.AEnd, 0.01f, phase.BEnd - 0.01f);
			phase.BEnd = std::clamp(phase.BEnd, phase.AEnd + 0.01f, 0.99f);
			if (editor.SelectedAttack == 3)
				GameTuning::Animation().Attack1RaiseEndNormalizedTime = (std::min)(
					GameTuning::Animation().Attack1RaiseEndNormalizedTime, phase.AEnd - 0.001f);
			AttackResponseTuning& response = AttackEditorResponse(editor.SelectedAttack);
			if ((editor.SelectedAttack == 0 || editor.SelectedAttack == 3) && player && player->UsesAttack1FullBody())
				ImGui::TextDisabled("振り上げは弱い減速カーブです。速さは振り上げ時間で調整します。");
			else DrawAttackEditorFloat("振り上げカーブ", response.StartupRate, 0.01f, 0.5f, 2.0f, "%.2f", "区間時間と終端を変えず、区間内の緩急だけを変えます。");
			DrawAttackEditorFloat("振り抜きカーブ", response.SwingRate, 0.01f, 0.5f, 2.0f, "%.2f", "区間の総時間を維持して緩急を変えます。旧/仮モデルの判定窓は姿勢の進行に追従します。");
			DrawAttackEditorFloat("戻り動作カーブ", response.RecoveryRate, 0.01f, 0.5f, 2.0f, "%.2f", "硬直時間を変えず、戻り動作の緩急だけを変えます。");
			if (PlayerCombo::NextAttack(AttackEditorStep(editor.SelectedAttack)) != 0)
			{
				ImGui::TextDisabled("予約受付の比率は攻撃1と攻撃3で共通です。");
				float& open = action.ComboInputStartRate;
				float& close = action.ComboInputEndRate;
				DrawAttackEditorFloat("次段入力の受付開始", open, 0.005f, 0.0f, close - 0.01f, "%.3f", "攻撃全体に対する割合です。見た目の区間境界とは別です。");
				DrawAttackEditorFloat("次段入力の受付終了", close, 0.005f, open + 0.01f, 1.0f, "%.3f", "この時刻を過ぎた入力は次段へ予約されません。");
			}
			DrawAttackEditorFloat("回避できるタイミング", response.DodgeRecoveryOpen, 0.005f, 0.5f, 1.0f, "%.3f", "攻撃後の硬直内での割合です。既存のキャンセル条件を調整します。");
			ImGui::SeparatorText("入力・移動・命中演出");
			DrawAttackEditorFloat("入力予約の猶予 [秒]", response.InputBufferSec, 0.002f, 0.0f, 0.166f, "%.3f", "入力時刻は実時間、実行可否はゲーム側の動作時刻で判定します。");
			if (PlayerCombo::NextAttack(AttackEditorStep(editor.SelectedAttack)) != 0) {
				DrawAttackEditorFloat("次段予約の保持 [秒]", response.ComboBufferSec, 0.005f, 0.0f, 0.40f, "%.3f", "受付前の入力を保持する時間です。回避の予約とは別です。");
				DrawAttackEditorFloat("次段へ移れるRecovery位置", response.ComboRecoveryOpen, 0.005f, 0.5f, 1.0f, "%.3f", "次段の予約があっても、この位置までは現在の攻撃を続けます。");
			}
			DrawAttackEditorFloat("移動できるRecovery位置", response.MoveRecoveryOpen, 0.005f, 0.5f, 1.0f, "%.3f", "移動入力で攻撃後の硬直を抜けられる位置です。");
			ImGui::TextDisabled("攻撃方向は振り始めまで最後の入力を受け付けます。予備動作中の身体は回しません。");
			DrawAttackEditorFloat("踏み込み補助の上限 [ゲーム距離]", response.ForwardAssist, 0.01f, 0.0f, 0.4f, "%.2f", "命中範囲を大きくせず、既存の衝突解決を通る前進量だけを補助します。");
			DrawAttackEditorFloat("方向補助の上限 [度]", response.TurnAssistDeg, 0.5f, 0.0f, 25.0f, "%.1f", "入力がない攻撃開始時のロックオン補助と、入力方向に沿う踏み込み補助の判定角度です。");
			if (editor.SelectedAttack != 1)
				DrawAttackEditorFloat("命中ヒットストップ倍率", response.HitStopScale, 0.05f, 0.0f, 3.0f, "%.2f", "基準ヒットストップと攻撃種別の倍率に重ねます。");
			DrawAttackEditorFloat(editor.SelectedAttack == 3 ? "最大溜めのスタミナ消費" : "通常攻撃共通のスタミナ消費",
				editor.SelectedAttack == 3 ? action.ChargedAttackStaminaCost : action.AttackStaminaCost,
				0.5f, 0.0f, 100.0f, "%.1f", "通常攻撃3段は共通消費です。最大溜めのみ専用値を使います。");
			ImGui::SeparatorText("剣の命中演出");
			static bool editFullChargeShake = false;
			if (editor.SelectedAttack == 3) ImGui::Checkbox("最大溜めの演出を編集", &editFullChargeShake);
			const std::size_t shakeIndex = editor.SelectedAttack == 3 ? (editFullChargeShake ? 4u : 3u) :
				static_cast<std::size_t>(editor.SelectedAttack);
			auto& shake = SwordImpactShake::Settings().Profiles[shakeIndex];
			if (editor.SelectedAttack == 1) ImGui::TextDisabled("2段目のパリィ成功は専用の演出値を使用します。壁への接触はここで調整できます。");
			else {
				DrawAttackEditorFloat("敵命中のカメラ強さ [ゲーム距離]", shake.Enemy.Strength, 0.005f, 0.0f, 0.2f, "%.3f", "この攻撃の剣命中だけに適用します。複数命中時はカメラ側で強い値を選びます。");
				DrawAttackEditorFloat("敵命中のカメラ時間 [秒]", shake.Enemy.Seconds, 0.005f, 0.0f, 0.4f, "%.3f", "共通の衝撃時間上限で制限します。");
				DrawAttackEditorFloat("敵命中の追加停止倍率", shake.EnemyHitStopScale, 0.05f, 0.0f, 3.0f, "%.2f", "攻撃のヒットストップ倍率に重ねます。");
			}
			DrawAttackEditorFloat("壁命中のカメラ強さ [ゲーム距離]", shake.Wall.Strength, 0.005f, 0.0f, 0.2f, "%.3f", "剣と壁の接触時だけに適用します。");
			DrawAttackEditorFloat("壁命中のカメラ時間 [秒]", shake.Wall.Seconds, 0.005f, 0.0f, 0.4f, "%.3f", "共通の衝撃時間上限で制限します。");
			DrawAttackEditorFloat("共通ヒットストップ基準 [秒]", action.HitStopSec, 0.005f, 0.0f, 0.3f, "%.3f", "全攻撃で共有する基準値です。攻撃ごとの倍率は上で調整します。");
			DrawAttackEditorFloat("共通衝撃カメラ上限 [秒]", action.ImpactShakeMaxSec, 0.005f, 0.0f, 0.4f, "%.3f", "全攻撃に共通の上限です。剣の強さと時間は攻撃ごとに独立しています。");
			DrawAttackEditorFloat("剣の風切り音量 [0～1]", GameTuning::Audio().PlayerAttackSeVolume, 0.01f, 0.0f, 1.0f, "%.2f", "全攻撃で共有する振り始めの音量です。");
			DrawAttackEditorFloat("剣の風切り音程", GameTuning::Audio().AttackSePitch, 0.01f, 0.5f, 2.0f, "%.2f", "全攻撃で共有する振り始めの音程です。");
			DrawAttackEditorFloat("命中音量 [0～1]", action.HitSEVolume, 0.01f, 0.0f, 1.0f, "%.2f", "全攻撃で共有します。命中種別ごとの既存音声素材を維持します。");
			ImGui::SeparatorText("攻撃へ切り替わるCrossFade");
			DrawAttackEditorFloat("待機から攻撃", action.IdleAttackBlendSec, 0.002f, 0.0f, 0.30f, "%.3f 秒", "待機から攻撃へ姿勢を混ぜる時間です。");
			DrawAttackEditorFloat("歩きから攻撃", action.WalkAttackBlendSec, 0.002f, 0.0f, 0.30f, "%.3f 秒", "歩きから攻撃へ姿勢を混ぜる時間です。");
			DrawAttackEditorFloat("走りから攻撃", action.RunAttackBlendSec, 0.002f, 0.0f, 0.30f, "%.3f 秒", "走りから攻撃へ姿勢を混ぜる時間です。");
		}
		else ImGui::TextDisabled("A表示中または実攻撃中のため編集をロックしています。");
		ImGui::TreePop();
	}

	ImGui::SeparatorText("実行状態");
	if ((editor.SelectedAttack == 0 || editor.SelectedAttack == 3) && player && player->UsesAttack1FullBody())
	{
		ImGui::Text("胴体の追加ひねり：%.2f度", player->GetAttack1BodyTwist());
		const auto legs=player->GetAttack1LegDebug();
		if(legs.Valid) ImGui::Text("右足の前後差：%+.3f / 左膝：%.1f度 / 右膝：%.1f度",legs.ForwardSeparation,legs.Flex[0],legs.Flex[1]);
		if(legs.Valid) ImGui::Text("本体の前進：%.3f",legs.ActorTravel);
		ImGui::TextDisabled("膝は0度で伸び切りです。");
	}
	if (editor.SelectedAttack == 3 && player)
	{
		const float held = editor.Mode==0 ? std::clamp((std::min)(editor.PreviewElapsedSec,editor.PreviewReleaseSec),0.0f,action.Attack1ChargeSec)
			: player->GetCurrentChargeTimeSec();
		ImGui::Text("入力保持時間：%.3f / %.3f秒　溜め率：%.1f%%",held,action.Attack1ChargeSec,
			100.0f*held/(std::max)(action.Attack1ChargeSec,0.001f));
		ImGui::Text("引き込み量：%.3f（強さ込み）",player->GetChargeDrawbackAmount());
		if (drawbackMode) ImGui::TextDisabled("腕上げ後のFBX位置は固定。引き込みは専用のLocal Pose補正です。");
	}
	ImGui::Text("選択対象：%s / 実際のクリップ：%s", attackNames[editor.SelectedAttack], player ? player->GetCurrentAnimationClipName() : "なし");
	ImGui::Text("現在の動作区間：%s", editor.Mode == 0
		? (editor.SelectedAttack == 3 ? chargeSegments[currentSegment] : normalSegments[currentSegment])
		: (player ? CurrentActionPhaseText(*player) : "None"));
	if (editor.Mode == 0)
		ImGui::Text("ゲーム側Preview時間：%.3f / %.3f秒", editor.PreviewElapsedSec, previewTotalSec);
	else if (player)
		ImGui::Text("本番Action進行率：%.3f（HitStopを含まないGameplay時間）", player->GetActionNormalizedTime());
	ImGui::Text("元FBX時刻：%.3f秒 / 正規化：%.3f", player ? player->GetAnimationTimeSeconds() : 0.0f, player ? player->GetAnimationNormalizedTime() : 0.0f);
	ImGui::Text("攻撃判定：%s / 次段予約：%s / 比較設定：%s",
		player && player->IsAttackHitWindowActive() ? "有効" : "無効",
		player && player->IsComboInputBuffered() ? "あり" : "なし",
		editor.UsingA ? "A（変更前）" : "B（調整中）");
	if (editor.Mode == 0) ImGui::TextDisabled("プレビューではダメージ・スタミナ・効果音・振動・座標移動を停止します。");
	else ImGui::TextDisabled("実入力テストは本番と同じ入力・状態遷移・判定を使用します。ゲーム画面へフォーカスを戻して操作してください。");

	ImGui::SeparatorText("A/B比較・履歴・保存");
	if ((editor.SelectedAttack == 0 || editor.SelectedAttack == 3) && !editor.UsingA)
	{
		if (ImGui::Button("今回の歩幅・減速調整前をAに設定"))
		{
			editor.A = CaptureAttackAnimationEditorSnapshot();
			editor.A.Animation.Attack1LowerBodyRevision = 1.0f;
			editor.A.Animation.Attack1StepLead = 0.95f;
			editor.A.Animation.Attack1HipShift = 0.70f;
			editor.A.Animation.Attack1RaiseDecelStrength = 0.0f;
		}
		ImGui::TextDisabled("Aも前回の脚の連動を維持。今回の歩幅と振り上げ終盤の差を比較します。");
	}
	if (ImGui::Button("A：変更前"))
	{
		if (!editor.UsingA) editor.B = CaptureAttackAnimationEditorSnapshot();
		ApplyAttackAnimationEditorSnapshot(editor.A);
		editor.UsingA = true;
		editor.PreviewElapsedSec = 0.0f;
	}
	ImGui::SameLine();
	if (ImGui::Button("B：調整中"))
	{
		if (editor.UsingA) ApplyAttackAnimationEditorSnapshot(editor.B);
		editor.UsingA = false;
		editor.PreviewElapsedSec = 0.0f;
	}
	ImGui::SameLine();
	const bool undoDisabled = editor.Undo.empty() || editor.UsingA;
	if (undoDisabled) ImGui::BeginDisabled();
	if (ImGui::Button("元に戻す（Undo）"))
	{
		editor.Redo.push_back(CaptureAttackAnimationEditorSnapshot());
		ApplyAttackAnimationEditorSnapshot(editor.Undo.back());
		editor.Undo.pop_back();
		editor.Dirty = true;
	}
	if (undoDisabled) ImGui::EndDisabled();
	ImGui::SameLine();
	const bool redoDisabled = editor.Redo.empty() || editor.UsingA;
	if (redoDisabled) ImGui::BeginDisabled();
	if (ImGui::Button("やり直す（Redo）"))
	{
		editor.Undo.push_back(CaptureAttackAnimationEditorSnapshot());
		ApplyAttackAnimationEditorSnapshot(editor.Redo.back());
		editor.Redo.pop_back();
		editor.Dirty = true;
	}
	if (redoDisabled) ImGui::EndDisabled();
	if (editor.UsingA) ImGui::BeginDisabled();
	if (ImGui::Button("調整値を保存"))
	{
		if (GameTuning::SaveToFile())
		{
			editor.A = CaptureAttackAnimationEditorSnapshot();
			editor.B = editor.A;
			editor.Dirty = false;
			editor.Undo.clear();
			editor.Redo.clear();
		}
	}
	if (editor.UsingA) ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("保存値を再読込"))
	{
		if (GameTuning::LoadFromFile())
		{
			editor.A = CaptureAttackAnimationEditorSnapshot();
			editor.B = editor.A;
			editor.UsingA = false;
			editor.Dirty = false;
			editor.Undo.clear();
			editor.Redo.clear();
		}
	}
	ImGui::TextWrapped("%s", GameTuning::GetLastFileMessage());

	if (player)
	{
		player->SetAttackAnimationPreview(
			editor.Mode == 0,
			AttackEditorStep(editor.SelectedAttack),
			AttackEditorCharged(editor.SelectedAttack),
			editor.PreviewElapsedSec,
			editor.PreviewReleaseSec);
	}
}
