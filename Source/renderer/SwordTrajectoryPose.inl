// Shared by the workshop preview, .pose playback and the in-game skinning path.
void CpuSkinnedMesh::SampleWorkshopPose(float time,int mode)
{
    SetEditedNormalizedTime(time);m_PoseOnlySample=true;
    Update(0.f,mode);m_PoseOnlySample=false;
}

bool CpuSkinnedMesh::GetEmbeddedSwordGeometry(std::string& node,Vector3& grip,Vector3& tip) const
{
    if(m_EmbeddedSwordNode.empty())return false;
    node=m_EmbeddedSwordNode;grip=m_EmbeddedSwordGrip;tip=m_EmbeddedSwordTip;return true;
}

void CpuSkinnedMesh::BuildEmbeddedSwordGeometry(const std::vector<bool>& swordVertices,bool legacyHunter)
{
    m_EmbeddedSwordNode.clear();
    const char* socket=legacyHunter?"mixamorig:RightHand":"Weapon.R";
    const auto found=m_BoneIndexMap.find(socket);if(found==m_BoneIndexMap.end())return;
    const int bone=found->second;
    float longest=0,shortest=FLT_MAX;Vector3 tip{},closest{};
    std::vector<Vector3> handleMesh;
    // The legacy blade is skinned to the hand itself; its Weapon node has no
    // vertex weights. The existing sword mask excludes the glove vertices.
    for(size_t i=0;i<m_BaseVertices.size() && i<m_VertexWeights.size();++i){
        if(!swordVertices[i])continue;
        const auto& w=m_VertexWeights[i];float weight=0;
        for(int slot=0;slot<4;++slot)if(w.BoneIndices[slot]==bone)weight+=w.Weights[slot];
        if(weight<.999f)continue;
        const Vector3 p=Vector3::Transform(m_BaseVertices[i].position,m_Bones[bone].OffsetMatrix);
        const float distance=p.LengthSquared();
        if(distance>longest){longest=distance;tip=p;}
        if(distance<shortest){shortest=distance;closest=p;}
        if(legacyHunter)handleMesh.push_back(p);
    }
    if(longest<1e-10f)return;
    Vector3 grip{};
    if(legacyHunter){
        const Vector3 axis=SwordTrajectory::Unit(tip-closest);
        float start=FLT_MAX;for(const auto& p:handleMesh)start=(std::min)(start,p.Dot(axis));
        const float length=tip.Dot(axis)-start;if(length<1e-5f)return;
        const auto finger=std::find_if(m_Nodes.begin(),m_Nodes.end(),[](const NodeInfo& n){return n.Name=="mixamorig:RightHandMiddle1";});
        const float palm=finger==m_Nodes.end()?start+length*.05f:finger->LocalTransform.Translation().Dot(axis);
        const float section=std::clamp(palm,start+length*.02f,start+length*.08f);
        int count=0;
        for(const auto& p:handleMesh)if(std::abs(p.Dot(axis)-section)<=length*.03f){grip+=p;++count;}
        if(count==0)return;
        grip/=static_cast<float>(count);
        grip+=axis*(section-grip.Dot(axis));
    }
    m_EmbeddedSwordNode=socket;m_EmbeddedSwordGrip=grip;m_EmbeddedSwordTip=tip;
}

void CpuSkinnedMesh::PrepareSwordPaths(const AnimationClip* clip)
{
    if(!m_PoseEditsEnabled || !clip)return;
    auto edit=m_PoseEdits.find(clip->Name);
    if (edit == m_PoseEdits.end()) return;
    const auto& poseEdit = edit->second;
    if (poseEdit.SwordPaths.empty() && poseEdit.SwordFrames.Keys.empty()) return;
    const float time=clip->DurationTicks>0?static_cast<float>(m_CurrentTicks/clip->DurationTicks):0;
    const auto map=GetClipTimeMap(clip->Name);
    auto find=[&](const std::string& name){for(int i=0;i<static_cast<int>(m_Nodes.size());++i)if(m_Nodes[i].Name==name)return i;return -1;};
    bool sampled=false;
    const auto sampleBase = [&] {
        if (sampled) return;
        m_SamplingSwordBase = true;
        UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
        sampled = true;
    };
    for(const auto& path:poseEdit.SwordPaths){
        // Endpoints are exactly the incoming pose, including earlier layers.
        if(time<=path.Begin || time>=path.End)continue;
        sampleBase();
        const int upper=find(path.Upper),lower=find(path.Lower),hand=find(path.Hand),clavicle=find(path.Clavicle);
        if(upper<0 || lower<0 || hand<0)continue;
        const double begin=map.NormalizedAtSource(path.Begin),end=map.NormalizedAtSource(path.End);
        if(end-begin<1e-9)continue;
        const float t=std::clamp(static_cast<float>((map.NormalizedAtSource(time)-begin)/(end-begin)),0.f,1.f);
        SwordTrajectory::Chain chain;if(!ReadSwordArmChain(path,chain))continue;
        const int indices[]={clavicle,upper,lower,hand};
        const Vector3 direction=SwordTrajectory::Arc(path.From,path.To,t,path.ArcNormal);
        const Vector3 pole=SwordTrajectory::Arc(path.PoleFrom,path.PoleTo,t,path.ArcNormal);
        const auto result=path.Samples.empty()?SwordTrajectory::Solve(chain,direction,pole,path.Limits,SwordTrajectory::Weight(t,path.Limits)):
            SwordTrajectory::ApplySamples(chain,path,t,direction,pole);
        m_SwordPathResults.push_back(result);
        for(int j=0;j<4;++j)if(indices[j]>=0)m_SwordRotations[indices[j]]=result.Rotations[j];
        UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
    }
    const auto& frames = poseEdit.SwordFrames;
    if (!frames.Keys.empty())
    {
        const auto offset = PlayerPoseAnimation::Evaluate(frames.Keys, time).Rotation;
        const int hand = find(frames.Hand);
        if (hand >= 0 && (offset.x != 0.0f || offset.y != 0.0f || offset.z != 0.0f))
        {
            // Match the exact displayed wrist, including every active range correction.
            sampleBase();
            const auto current = m_CurrentLocalPose[hand].Rotation;
            auto rotation = Quaternion::CreateFromRotationMatrix(
                Matrix::CreateFromQuaternion(offset) * Matrix::CreateFromQuaternion(current));
            rotation.Normalize();
            m_SwordRotations[hand] = rotation;
        }
    }
    m_SamplingSwordBase=false;
}

bool CpuSkinnedMesh::ReadSwordArmChain(const SwordTrajectory::Segment& path,SwordTrajectory::Chain& chain) const
{
    auto find=[&](const std::string& name){for(int i=0;i<static_cast<int>(m_Nodes.size());++i)if(m_Nodes[i].Name==name)return i;return -1;};
    const int upper=find(path.Upper),lower=find(path.Lower),hand=find(path.Hand),clavicle=find(path.Clavicle);
    if(upper<0||lower<0||hand<0||m_CurrentLocalPose.size()!=m_Nodes.size())return false;
    chain={};chain.HasClavicle=clavicle>=0;const int indices[]={clavicle,upper,lower,hand};
    const int parent=m_Nodes[clavicle>=0?clavicle:upper].Parent;
    chain.Parent=parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform;
    for(int j=0;j<4;++j)if(indices[j]>=0){const auto& p=m_CurrentLocalPose[indices[j]];chain.Joints[j]={p.Position,p.Scale,p.Rotation};}
    const int knuckle=find("mixamorig:RightHandMiddle1");
    const Matrix& handBind=m_Nodes[hand].LocalTransform;
    // The compact Hunter rig has no finger nodes. In that case continue the
    // forearm axis through the bind wrist and express it in hand coordinates.
    chain.HandAxis=SwordTrajectory::Unit(knuckle>=0&&m_Nodes[knuckle].Parent==hand?m_Nodes[knuckle].LocalTransform.Translation():
        Vector3::TransformNormal(handBind.Translation(),handBind.Invert()));
    chain.GripLocal=path.GripLocal;chain.TipLocal=path.TipLocal;
    if(!path.GeometryNode.empty()){
        const int geometry=find(path.GeometryNode);if(geometry<0)return false;
        const Matrix local=m_NodeModelTransforms[geometry]*m_NodeModelTransforms[hand].Invert();
        chain.GripLocal=Vector3::Transform(path.GripLocal,local);chain.TipLocal=Vector3::Transform(path.TipLocal,local);
    }
    const int hips=find("mixamorig:Hips"),chest=find("mixamorig:Spine2");
    const int h=hips>=0?hips:find("Pelvis"),c=chest>=0?chest:find("Chest");
    if(h>=0&&c>=0){chain.TorsoA=m_NodeModelTransforms[h].Translation();chain.TorsoB=m_NodeModelTransforms[c].Translation();
        chain.TorsoRadius=Vector3::Distance(m_NodeModelTransforms[upper].Translation(),chain.TorsoB)*.55f;}
    return true;
}
