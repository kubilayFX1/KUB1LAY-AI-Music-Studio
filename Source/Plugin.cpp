#include "Plugin.h"
#include <cmath>
using APVTS=juce::AudioProcessorValueTreeState;

namespace {
struct Sound:juce::SynthesiserSound {
 explicit Sound(int ch):channel(ch){}
 bool appliesToNote(int) override{return true;} bool appliesToChannel(int ch) override{return ch==channel;}
 int channel;
};
struct Voice:juce::SynthesiserVoice {
 explicit Voice(APVTS& p,int laneIndex):state(p),lane(laneIndex),cutoffParam(p.getRawParameterValue("cutoff")){const auto suffix=juce::String(laneIndex);adsrParams={p.getRawParameterValue("attack"+suffix),p.getRawParameterValue("decay"+suffix),p.getRawParameterValue("sustain"+suffix),p.getRawParameterValue("release"+suffix)};}
 bool canPlaySound(juce::SynthesiserSound* s) override{return dynamic_cast<Sound*>(s)!=nullptr;}
 void startNote(int n,float v,juce::SynthesiserSound*,int) override {
  note=n; freq=juce::MidiMessage::getMidiNoteInHertz(n); phase=0; age=0; amp=v*0.28f;
  env.setSampleRate(getSampleRate());
  env.setParameters({adsrParams[0]->load(),adsrParams[1]->load(),adsrParams[2]->load(),adsrParams[3]->load()});
  env.noteOn();
 }
 void stopNote(float,bool tail) override { if(tail) env.noteOff(); else {env.reset();clearCurrentNote();} }
 void pitchWheelMoved(int) override{} void controllerMoved(int,int) override{}
 void renderNextBlock(juce::AudioBuffer<float>& out,int start,int count) override {
  if(!isVoiceActive()) return; const auto sr=getSampleRate();
  const auto cut=juce::jmin(cutoffParam->load(),(float)sr*0.45f);
  const auto k=1.0f-std::exp(-juce::MathConstants<float>::twoPi*cut/(float)sr);
  for(int i=start;i<start+count;++i,++age) {
   float x=0;
   if(note==120) { double f=42.0+100.0*std::exp(-age/(sr*0.035)); x=(float)std::sin(phase*juce::MathConstants<double>::twoPi)*std::exp(-age/(sr*0.22)); phase+=f/sr; }
   else if(note==121 || note==122) { double z=std::sin((double)(age*(note==121?127:311)+31)*12.9898)*43758.5453; x=(float)(2.0*(z-std::floor(z))-1.0)*std::exp(-age/(sr*(note==121?0.09:0.025))); }
   else { double step=freq/sr; x=(float)(2.0*phase-1.0); if(phase<step){double t=phase/step;x-=(float)(t+t-t*t-1.0);} else if(phase>1.0-step){double t=(phase-1.0)/step;x-=(float)(t*t+t+t+1.0);} phase+=step;if(phase>=1.0)phase-=1.0; }
   low+=k*(x-low); float y=low*amp*env.getNextSample();
   for(int ch=0;ch<out.getNumChannels();++ch)out.addSample(ch,i,y);
   if(!env.isActive()){clearCurrentNote();break;}
  }
 }
 APVTS& state; const int lane; std::atomic<float>* cutoffParam; std::array<std::atomic<float>*,4> adsrParams{}; juce::ADSR env; double phase=0,freq=440; float amp=0,low=0; int note=60,age=0;
};
APVTS::ParameterLayout parameters() {
 auto p=[](const char* id,const char* name,float lo,float hi,float def){
  juce::NormalisableRange<float> r(lo,hi); if(lo>0)r.setSkewForCentre(std::sqrt(lo*hi));
  return std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,r,def);
 };
 std::vector<std::unique_ptr<juce::RangedAudioParameter>> result;
 result.push_back(p("gain","Master",0.001f,1,0.75f));
 result.push_back(p("cutoff","Tone",80,18000,9000));
 for(int lane=0;lane<4;++lane){
  const auto suffix=juce::String(lane);
  result.push_back(p(("attack"+suffix).toRawUTF8(),("Attack "+suffix).toRawUTF8(),0.001f,5.0f,0.01f));
  result.push_back(p(("decay"+suffix).toRawUTF8(),("Decay "+suffix).toRawUTF8(),0.001f,5.0f,0.15f));
  result.push_back(p(("sustain"+suffix).toRawUTF8(),("Sustain "+suffix).toRawUTF8(),0.0f,1.0f,0.75f));
  result.push_back(p(("release"+suffix).toRawUTF8(),("Release "+suffix).toRawUTF8(),0.01f,8.0f,0.18f));
  result.push_back(p(("volume"+suffix).toRawUTF8(),("Track Volume "+suffix).toRawUTF8(),0.0f,1.0f,0.8f));
  result.push_back(p(("pan"+suffix).toRawUTF8(),("Track Pan "+suffix).toRawUTF8(),-1.0f,1.0f,0.0f));
  result.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"mute"+suffix,1},"Mute "+suffix,false));
  result.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"solo"+suffix,1},"Solo "+suffix,false));
 }
 return {result.begin(),result.end()};
}
struct Editor:juce::AudioProcessorEditor,juce::Timer {
 explicit Editor(StudioProcessor& p):AudioProcessorEditor(p),owner(p) {
  setSize(900,760);
  title.setText("KUB1LAY  /  AI MUSIC STUDIO",juce::dontSendNotification);
  title.setFont(juce::Font(juce::FontOptions(25.0f,juce::Font::bold)));
  title.setColour(juce::Label::textColourId,juce::Colour(0xfff2efff)); addAndMakeVisible(title);
  sub.setText("PATTERN WORKSPACE  •  4 TRACKS  •  16 STEPS",juce::dontSendNotification);
  sub.setColour(juce::Label::textColourId,juce::Colour(0xff9295b5)); addAndMakeVisible(sub);
  const char* names[4]={"MELODY","DRUMS","BASS","808"};
  for(int t=0;t<4;++t){
   labels[t].setText(names[t],juce::dontSendNotification);
   labels[t].setColour(juce::Label::textColourId,juce::Colour(0xffd8d5ed));
   labels[t].setFont(juce::Font(juce::FontOptions(14.0f,juce::Font::bold))); addAndMakeVisible(labels[t]);
   for(int s=0;s<16;++s){auto& b=grid[t][s]; b.setButtonText(juce::String(s+1)); b.setClickingTogglesState(true);
    b.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff252941));
    const juce::Colour cols[4]={juce::Colour(0xff9b68ff),juce::Colour(0xffe5a34a),juce::Colour(0xff4fc6b2),juce::Colour(0xffe36b86)};
    b.setColour(juce::TextButton::buttonOnColourId,cols[t]);
    b.onClick=[this,t,s]{owner.toggleStep(t,s);grid[t][s].setToggleState(owner.isStepOn(t,s),juce::dontSendNotification);}; addAndMakeVisible(b);
   }
  }
  play.setButtonText("PLAY"); play.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff7954d8));
  play.onClick=[this]{owner.setPlaying(true);}; addAndMakeVisible(play);
  stop.setButtonText("STOP"); stop.onClick=[this]{owner.setPlaying(false);}; addAndMakeVisible(stop);
  gen.setButtonText("GENERATE PATTERN"); gen.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff267f78));
  gen.onClick=[this]{owner.generatePattern();refresh();}; addAndMakeVisible(gen);
  trackSelect.addItem("MELODY",1); trackSelect.addItem("DRUMS",2);
  trackSelect.addItem("BASS",3); trackSelect.addItem("808",4);
  trackSelect.setSelectedId(1,juce::dontSendNotification);
  addAndMakeVisible(trackSelect);
  const char* envNames[4]={"ATTACK","DECAY","SUSTAIN","RELEASE"};
  const float envMin[4]={0.001f,0.001f,0.0f,0.01f};
  const float envMax[4]={5.0f,5.0f,1.0f,8.0f};
  const float envStep[4]={0.001f,0.001f,0.001f,0.001f};
  for(int i=0;i<4;++i){
   adsrLabels[i].setText(envNames[i],juce::dontSendNotification);
   adsrLabels[i].setColour(juce::Label::textColourId,juce::Colour(0xffc8c4e2));
   adsrLabels[i].setFont(juce::Font(juce::FontOptions(11.0f,juce::Font::bold)));
   addAndMakeVisible(adsrLabels[i]);
   adsrSliders[i].setRange(envMin[i],envMax[i],envStep[i]);
   adsrSliders[i].setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);
   adsrSliders[i].setNumDecimalPlacesToDisplay(2);
   addAndMakeVisible(adsrSliders[i]);
  }
  trackSelect.onChange=[this]{updateAdsrAttachments();};
  updateAdsrAttachments();
  setupMixerControls();
  auto setupNoteControl=[this](juce::Label& label,juce::Slider& slider,const juce::String& name,int value){
   label.setText(name,juce::dontSendNotification);label.setColour(juce::Label::textColourId,juce::Colour(0xff9295b5));addAndMakeVisible(label);
   slider.setRange(0,127,1);slider.setValue(value);slider.setTextBoxStyle(juce::Slider::TextBoxRight,false,38,22);addAndMakeVisible(slider);
  };
  setupNoteControl(rootNoteLabel,rootNote,"ROOT",60);
  setupNoteControl(lowNoteLabel,lowNote,"LOW",48);
  setupNoteControl(highNoteLabel,highNote,"HIGH",72);
  sampleButton.setButtonText("ADD ZONE");
  sampleButton.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff267f78));
  sampleButton.onClick=[this]{
   sampleChooser=std::make_unique<juce::FileChooser>("Choose an instrument sample",juce::File{},
                                                     "*.wav;*.wave;*.aif;*.aiff;*.flac;*.ogg");
   juce::Component::SafePointer<Editor> safeThis(this);
   sampleChooser->launchAsync(juce::FileBrowserComponent::openMode |
                              juce::FileBrowserComponent::canSelectFiles,
    [safeThis](const juce::FileChooser& chooser){
     if(safeThis==nullptr) return;
     const auto file=chooser.getResult();
     if(!file.existsAsFile()) return;
     std::string error;
     if(safeThis->owner.addInstrumentSampleZone(safeThis->trackSelect.getSelectedId()-1,file,(int)safeThis->lowNote.getValue(),(int)safeThis->highNote.getValue(),(int)safeThis->rootNote.getValue(),error))
      safeThis->sampleStatus.setText("ZONE ADDED: "+safeThis->trackSelect.getText()+" / "+file.getFileName()+" ("+juce::String(safeThis->owner.getInstrumentZoneCount(safeThis->trackSelect.getSelectedId()-1))+" zones)",juce::dontSendNotification);
     else
      safeThis->sampleStatus.setText("LOAD FAILED: "+juce::String(error),juce::dontSendNotification);
    });
  };
  addAndMakeVisible(sampleButton);
  sampleStatus.setText("Select a lane, set root MIDI note, then load a sample.",juce::dontSendNotification);
  sampleStatus.setColour(juce::Label::textColourId,juce::Colour(0xff9295b5));
  addAndMakeVisible(sampleStatus);

  bpmLabel.setText("BPM",juce::dontSendNotification); bpmLabel.setColour(juce::Label::textColourId,juce::Colours::lightgrey); addAndMakeVisible(bpmLabel);
  bpm.setRange(50,200,1); bpm.setValue(100); bpm.setTextBoxStyle(juce::Slider::TextBoxRight,false,55,22);
  bpm.onValueChange=[this]{owner.setBpm((float)bpm.getValue());}; addAndMakeVisible(bpm);
  masterLabel.setText("MASTER",juce::dontSendNotification); masterLabel.setColour(juce::Label::textColourId,juce::Colours::lightgrey); addAndMakeVisible(masterLabel);
  master.setRange(0,1,0.01); master.setValue(0.75); master.setTextBoxStyle(juce::Slider::TextBoxRight,false,45,22);
  attachment=std::make_unique<APVTS::SliderAttachment>(owner.params,"gain",master); addAndMakeVisible(master);
  refresh(); startTimerHz(15);
 }
 void paint(juce::Graphics& g) override {
  g.fillAll(juce::Colour(0xff101321)); g.setColour(juce::Colour(0xff1b2035));
  g.fillRoundedRectangle(18,91,(float)getWidth()-36,300,12);
  g.setColour(juce::Colour(0xff1b2035));
  g.fillRoundedRectangle(18,410,(float)getWidth()-36,108,12);
  g.setColour(juce::Colour(0xff1b2035)); g.fillRoundedRectangle(18,620,(float)getWidth()-36,124,12);
  g.setColour(juce::Colour(0xff353b58)); for(int i=0;i<=16;++i)g.drawVerticalLine(154+i*42,147,357);
  g.setColour(juce::Colour(0xffa6a9c4)); g.setFont(11);
  g.drawText("STEP SEQUENCER",32,105,160,20,juce::Justification::left);
  g.drawText("ENVELOPE  /  SELECT A TRACK TO EDIT ITS ADSR",32,420,620,20,juce::Justification::left);
 }
 void resized() override {
  title.setBounds(28,17,520,35); sub.setBounds(30,54,520,22); bpmLabel.setBounds(620,25,45,25); bpm.setBounds(660,20,180,34);
  int ys[4]={157,211,265,319}; for(int t=0;t<4;++t){labels[t].setBounds(32,ys[t],112,30);for(int s=0;s<16;++s)grid[t][s].setBounds(154+s*42,ys[t],34,30);}
  for(int i=0;i<4;++i){const int x=32+i*216;adsrLabels[i].setBounds(x,440,190,18);adsrSliders[i].setBounds(x,460,200,34);}
  play.setBounds(30,548,92,38); stop.setBounds(130,548,92,38); gen.setBounds(238,548,180,38);
  trackSelect.setBounds(420,548,100,30); lowNoteLabel.setBounds(524,538,34,18); lowNote.setBounds(522,555,66,26); highNoteLabel.setBounds(592,538,40,18); highNote.setBounds(590,555,72,26); rootNoteLabel.setBounds(666,538,42,18); rootNote.setBounds(664,555,72,26); sampleButton.setBounds(742,548,108,38); sampleStatus.setBounds(420,584,450,20);
  masterLabel.setBounds(620,62,65,24); master.setBounds(685,58,160,30);
  for(int t=0;t<4;++t){int x=28+t*216;mixerLabels[t].setBounds(x,628,180,18);volumeSliders[t].setBounds(x,648,180,26);panSliders[t].setBounds(x,677,180,26);muteButtons[t].setBounds(x,708,78,26);soloButtons[t].setBounds(x+84,708,78,26);}
 }
 private:
 void setupMixerControls(){
  const char* names[4]={"MELODY MIX","DRUMS MIX","BASS MIX","808 MIX"};
  for(int t=0;t<4;++t){
   mixerLabels[t].setText(names[t],juce::dontSendNotification);mixerLabels[t].setColour(juce::Label::textColourId,juce::Colour(0xffd8d5ed));addAndMakeVisible(mixerLabels[t]);
   volumeSliders[t].setRange(0.0,1.0,0.01);volumeSliders[t].setTextBoxStyle(juce::Slider::TextBoxRight,false,42,20);addAndMakeVisible(volumeSliders[t]);
   panSliders[t].setRange(-1.0,1.0,0.01);panSliders[t].setTextBoxStyle(juce::Slider::TextBoxRight,false,42,20);addAndMakeVisible(panSliders[t]);
   muteButtons[t].setButtonText("MUTE");soloButtons[t].setButtonText("SOLO");muteButtons[t].setClickingTogglesState(true);soloButtons[t].setClickingTogglesState(true);
   muteButtons[t].onClick=[this,t]{owner.params.getParameter("mute"+juce::String(t))->setValueNotifyingHost(muteButtons[t].getToggleState()?1.0f:0.0f);};
   soloButtons[t].onClick=[this,t]{owner.params.getParameter("solo"+juce::String(t))->setValueNotifyingHost(soloButtons[t].getToggleState()?1.0f:0.0f);};
   addAndMakeVisible(muteButtons[t]);addAndMakeVisible(soloButtons[t]);
   volumeAttachments[t]=std::make_unique<APVTS::SliderAttachment>(owner.params,"volume"+juce::String(t),volumeSliders[t]);
   panAttachments[t]=std::make_unique<APVTS::SliderAttachment>(owner.params,"pan"+juce::String(t),panSliders[t]);
  }
 }
 void updateAdsrAttachments(){
  const auto suffix=juce::String(juce::jlimit(0,3,trackSelect.getSelectedId()-1));
  const char* ids[4]={"attack","decay","sustain","release"};
  for(int i=0;i<4;++i)
   adsrAttachments[(size_t)i]=std::make_unique<APVTS::SliderAttachment>(owner.params,juce::String(ids[i])+suffix,adsrSliders[i]);
 }
 void refresh(){for(int t=0;t<4;++t)for(int s=0;s<16;++s)grid[t][s].setToggleState(owner.isStepOn(t,s),juce::dontSendNotification);}
 void timerCallback() override {int head=owner.getPlayhead();for(int t=0;t<4;++t){const bool muted=owner.isTrackMuted(t);const bool solo=owner.isTrackSolo(t);muteButtons[t].setToggleState(muted,juce::dontSendNotification);soloButtons[t].setToggleState(solo,juce::dontSendNotification);for(int s=0;s<16;++s)grid[t][s].setColour(juce::TextButton::textColourOffId,owner.isPlaying()&&s==head?juce::Colours::white:juce::Colour(0xffb8bad0));}}
 StudioProcessor& owner; juce::Label title,sub,labels[4],bpmLabel,masterLabel;
 juce::Label mixerLabels[4]; juce::Slider volumeSliders[4],panSliders[4]; juce::TextButton muteButtons[4],soloButtons[4];
 std::array<std::unique_ptr<APVTS::SliderAttachment>,4> volumeAttachments,panAttachments;
 juce::TextButton grid[4][16],play,stop,gen,sampleButton; juce::Label sampleStatus,rootNoteLabel,lowNoteLabel,highNoteLabel,adsrLabels[4]; juce::ComboBox trackSelect; juce::Slider rootNote,lowNote,highNote,bpm,master,adsrSliders[4];
 std::array<std::unique_ptr<APVTS::SliderAttachment>,4> adsrAttachments;
 std::unique_ptr<juce::FileChooser> sampleChooser;
 std::unique_ptr<APVTS::SliderAttachment> attachment;
};
}

StudioProcessor::StudioProcessor():AudioProcessor(BusesProperties().withOutput("Output",juce::AudioChannelSet::stereo(),true)),params(*this,nullptr,"STATE",parameters()){
 for(auto& row:pattern)for(auto& step:row)step.store(false);
 masterGainParam=params.getRawParameterValue("gain");
 for(int t=0;t<trackCount;++t){const auto suffix=juce::String(t);trackVolumeParams[(size_t)t]=params.getRawParameterValue("volume"+suffix);trackPanParams[(size_t)t]=params.getRawParameterValue("pan"+suffix);trackMuteParams[(size_t)t]=params.getRawParameterValue("mute"+suffix);trackSoloParams[(size_t)t]=params.getRawParameterValue("solo"+suffix);synths[(size_t)t].addSound(new Sound(t+1));for(int i=0;i<6;++i)synths[(size_t)t].addVoice(new Voice(params,t));}
}
void StudioProcessor::prepareToPlay(double sr,int maxBlock){
 currentSampleRate=sr;
 for(auto& laneSynth:synths)laneSynth.setCurrentPlaybackSampleRate(sr);
 for(auto& engine:sampleEngines)engine.prepare(sr);
 // Preallocate scratch space for unusually large host blocks; never resize in processBlock.
 constexpr int scratchCapacity=65536;
 const int preparedCapacity=juce::jmax(juce::jmax(1,maxBlock),scratchCapacity);
 for(auto& lane:laneBuffers)lane.setSize(2,preparedCapacity,false,false,true);
 // Reserve MIDI storage before audio starts; processBlock never grows this buffer.
 sequencerRenderMidi.ensureSize(sequencerMidiCapacityBytes);
 samplesUntilStep=0;
}
void StudioProcessor::releaseResources(){for(auto& laneSynth:synths)laneSynth.allNotesOff(0,false);for(auto& engine:sampleEngines)engine.reset();}
void StudioProcessor::reset(){for(auto& laneSynth:synths)laneSynth.allNotesOff(0,false);for(auto& engine:sampleEngines)engine.requestReset();samplesUntilStep=0;}
void StudioProcessor::toggleStep(int t,int s){if(t>=0&&t<4&&s>=0&&s<16)pattern[(size_t)t][(size_t)s].store(!pattern[(size_t)t][(size_t)s].load());}
bool StudioProcessor::isStepOn(int t,int s)const{return t>=0&&t<4&&s>=0&&s<16?pattern[(size_t)t][(size_t)s].load():false;}
void StudioProcessor::setPlaying(bool v){playing.store(v);if(v){playhead.store(0);samplesUntilStep=0;}else {for(auto& laneSynth:synths)laneSynth.allNotesOff(0,true);for(auto& engine:sampleEngines)engine.requestReset();}}
void StudioProcessor::generatePattern(){
 for(int s=0;s<16;++s){pattern[Melody][s].store(s==0||s==3||s==6||s==10||s==12||s==14);
 pattern[Drums][s].store(s%4==0||s==4||s==12||s==14);pattern[Bass][s].store(s==0||s==6||s==8||s==12);
 pattern[Sub808][s].store(s==0||s==7||s==10||s==12);}
}
void StudioProcessor::processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer& midi){
 juce::ScopedNoDenormals noDenormals;b.clear();
 const juce::MidiBuffer* renderMidi = &midi;
 const bool runSequencer = playing.load();
 // Keep headroom for generated events. If a host sends an unusually huge MIDI
 // block, preserve its input unchanged and skip only this block's sequencer notes.
 constexpr int sequencerEventReserveBytes = 16384;
 size_t hostMidiStorageBytes = 0;
 for (const auto metadata : midi)
  hostMidiStorageBytes += sizeof(int) * 2u + (size_t)metadata.numBytes;
 const bool hostMidiFits = hostMidiStorageBytes <= (size_t)(sequencerMidiCapacityBytes-sequencerEventReserveBytes);
 if(runSequencer && hostMidiFits){
  sequencerRenderMidi.clear();
  sequencerRenderMidi.addEvents(midi,0,b.getNumSamples(),0);
  renderMidi = &sequencerRenderMidi;
 }
 if(runSequencer){double len=currentSampleRate*60.0/(double)bpm.load()/4.0;
  for(int i=0;i<b.getNumSamples();++i){if(samplesUntilStep<=0){int s=playhead.load()%16;int off=juce::jmin(b.getNumSamples()-1,i+(int)(len*0.45));
   int notes[4]={60+(s%7)+((s%4==0)?12:0),s%4==0?120:(s%4==2?122:121),36+(s%3)*5,36+(s%2)*12};
   if(hostMidiFits)for(int t=0;t<4;++t)if(pattern[(size_t)t][(size_t)s].load()){float vel=t==Drums?0.85f:t==Sub808?0.95f:0.72f;sequencerRenderMidi.addEvent(juce::MidiMessage::noteOn(t+1,notes[t],vel),i);sequencerRenderMidi.addEvent(juce::MidiMessage::noteOff(t+1,notes[t]),off);}
   playhead.store((s+1)%16);samplesUntilStep+=len;}samplesUntilStep-=1.0;}
 }
 bool anySolo=false;for(int track=0;track<trackCount;++track)anySolo=anySolo||trackSoloParams[(size_t)track]->load()>0.5f;
 for(int track=0;track<trackCount;++track){
  auto& lane=laneBuffers[(size_t)track];if(lane.getNumSamples()<b.getNumSamples())continue;lane.clear(0,b.getNumSamples());
  if(sampleEngines[(size_t)track].hasSample())sampleEngines[(size_t)track].processBlock(lane,*renderMidi,track+1,b.getNumSamples());else synths[(size_t)track].renderNextBlock(lane,*renderMidi,0,b.getNumSamples());
  const bool muted=trackMuteParams[(size_t)track]->load()>0.5f;const bool solo=trackSoloParams[(size_t)track]->load()>0.5f;
  if(muted||(anySolo&&!solo))continue;
  const float gain=trackVolumeParams[(size_t)track]->load();const float pan=trackPanParams[(size_t)track]->load();
  const float left=gain*std::sqrt(0.5f*(1.0f-pan));const float right=gain*std::sqrt(0.5f*(1.0f+pan));
  for(int sample=0;sample<b.getNumSamples();++sample){b.addSample(0,sample,lane.getSample(0,sample)*left);if(b.getNumChannels()>1) b.addSample(1,sample,lane.getSample(1,sample)*right);}
 }
 b.applyGain(masterGainParam->load());
}
juce::AudioProcessorEditor* StudioProcessor::createEditor(){return new Editor(*this);}
void StudioProcessor::getStateInformation(juce::MemoryBlock& d){
 auto st=params.copyState();
 for(int t=0;t<4;++t){
  for(int step=0;step<16;++step)st.setProperty("p"+juce::String(t)+"_"+juce::String(step),isStepOn(t,step),nullptr);
  const auto& zones=sampleZones[(size_t)t];
  st.setProperty("zoneCount"+juce::String(t),(int)zones.size(),nullptr);
  for(size_t z=0;z<zones.size();++z){
   const auto prefix="zone"+juce::String(t)+"_"+juce::String((int)z)+"_";
   st.setProperty(prefix+"path",zones[z].path,nullptr);
   st.setProperty(prefix+"low",zones[z].low,nullptr);
   st.setProperty(prefix+"high",zones[z].high,nullptr);
   st.setProperty(prefix+"root",zones[z].root,nullptr);
  }
 }
 st.setProperty("bpm",getBpm(),nullptr);
 if(auto x=st.createXml())copyXmlToBinary(*x,d);
}
void StudioProcessor::setStateInformation(const void* data,int size){
 if(auto x=getXmlFromBinary(data,size))if(x->hasTagName(params.state.getType())){
  auto st=juce::ValueTree::fromXml(*x);params.replaceState(st);setBpm((float)st.getProperty("bpm",100.0));
  for(int t=0;t<4;++t){
   for(int step=0;step<16;++step)pattern[(size_t)t][(size_t)step].store((bool)st.getProperty("p"+juce::String(t)+"_"+juce::String(step),false));
   clearInstrumentSample(t);
   const int zoneCount=juce::jlimit(0,kubilay::audio::RealtimeSampleEngine::maximumZones,(int)st.getProperty("zoneCount"+juce::String(t),0));
   for(int z=0;z<zoneCount;++z){
    const auto prefix="zone"+juce::String(t)+"_"+juce::String(z)+"_";
    const juce::String path=st.getProperty(prefix+"path",juce::String{}).toString();
    const int low=(int)st.getProperty(prefix+"low",0);
    const int high=(int)st.getProperty(prefix+"high",127);
    const int root=(int)st.getProperty(prefix+"root",60);
    if(path.isNotEmpty() && juce::File(path).existsAsFile()){
     std::string error;addInstrumentSampleZone(t,juce::File(path),low,high,root,error);
    }
   }
  }
 }
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new StudioProcessor();}
