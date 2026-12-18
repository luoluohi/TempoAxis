-- Use a local in-memory Resolve double. This test never contacts a project.
local score=("a"):rep(32)
local prefix="TempoAxis:section:v1:"
local markers={
    [25]={name="A",color="Cyan",customData="mine"},
    [60]={name="manual",color="Cyan",customData=prefix.."test:1"},
    [100]={name="cut",color="Green",customData=prefix..score..":0"}
}
local tc="01:00:00:00"
local function copy(m)
    local out={};for k,v in pairs(m) do out[k]=v end;return out
end
local item={
    GetStart=function() return 216050 end,
    GetLeftOffset=function() return 5.5 end,
    GetMediaPoolItem=function()return {GetClipProperty=function()return "试听.wav" end}end
}
local timeline={
    GetUniqueId=function()return "t" end,
    GetName=function()return "乐谱\tTimeline #1" end,
    GetStartFrame=function()return 216000 end,
    GetEndFrame=function()return 217000 end,
    GetSetting=function()return "60" end,
    GetStartTimecode=function()return "01:00:00:00" end,
    GetCurrentTimecode=function()return tc end,
    SetCurrentTimecode=function(_,s)tc=s;return true end,
    GetTrackCount=function()return 1 end,
    GetItemListInTrack=function()return {item} end,
    GetMarkers=function()return copy(markers) end,
    AddMarker=function(_,pos,col,name,note,len,tag)
        assert(not markers[pos],"overwrote an existing marker")
        if pos==52 then return false end
        markers[pos]={color=col,name=name,customData=tag,note=note,len=len}
        return true
    end,
    DeleteMarkerByCustomData=function(_,tag)
        for k,m in pairs(markers) do
            if tag==m.customData then
                assert(k~=25 and k~=60 and k~=100,"deleted a manual marker")
                markers[k]=nil;return true
            end
        end
        return false
    end
}
local project={GetUniqueId=function()return "p" end,GetCurrentTimeline=function()return timeline end}
local manager={GetCurrentProject=function()return project end}
local api={GetProjectManager=function()return manager end}
local function hex(s)return (s:gsub(".",function(ch)return ("%02x"):format(ch:byte()) end)) end
local seq=0
local function ask(request,reply)
    seq=seq+1
    local sent=false
    local response=""
    local stdout={
        setvbuf=function()end,flush=function()end,
        write=function(_,...)response=response..table.concat({...})end
    }
    local env=setmetatable({
        bmd={scriptapp=function(k)assert(k=="Resolve");return api end},
        io={stdout=stdout,lines=function()return function()
            if not sent then sent=true;return tostring(seq).."\t"..request end
            return "QUIT"
        end end}
    },{__index=_G})
    local script=assert(loadfile("runtime/Bridge.lua"))
    setfenv(script,env)
    script()
    local expected="TA1\t"..seq.."\t"..reply
    assert(response:sub(1,#expected)==expected,"bad response "..response.." expected "..expected)
end
local function req(op,suffix)return op.."\tp/t\t60/01:00:00:00"..(suffix or "") end
ask("I","OK\tp/t\t216000\t1000\t60\t01:00:00:00\t01:00:00:00\n")
ask("I\ttitle","OK\tp/t\t216000\t1000\t60\t01:00:00:00\t01:00:00:00\t"..hex(timeline:GetName()).."\n")
ask(req("O"),"OK\t44.500000000\t"..hex("试听.wav").."\t1\n")
timeline.GetItemListInTrack=function()return {item,item}end
ask(req("O"),"OK\t0\t-\t0\n")
ask("J\tp/other\t60/01:00:00:00\t01:00:01:00\t60","ERR\tchanged\n")
ask("J\tp/t\t24/01:00:00:00\t01:00:01:00\t60","ERR\tchanged\n")
ask(req("J","\t01:00:00:06\t-1"),"ERR\trange\n")
ask(req("J","\t01:00:00:00\t1000"),"ERR\trange\n")
ask(req("J","\twrong\t120"),"ERR\tformat\n")
assert(tc=="01:00:00:00")
ask(req("J","\t01:00:02:00\t120"),"OK\t01:00:02:00\n")
local m=req("M","\t"..score.."\t20,1,41\t25,2,42\t40,4,"..hex("间奏").."\t52,5,44\t-1,6,45\t1000,7,46")
ask(m.."\tbroken","ERR\tapi\t")
assert(not markers[20],"partial write on malformed input")
ask(m,"OK\t2\t0\t1\t1\t2\n")
assert(markers[20].name=="A" and markers[20].len==1 and markers[40].name=="间奏")
ask(m,"OK\t0\t2\t1\t1\t2\n")
markers[50]=markers[20];markers[20]=nil
ask(m,"OK\t0\t1\t2\t1\t2\n")
ask("C\tp/other\t60/01:00:00:00","ERR\tchanged\n")
assert(markers[50])
ask(req("C"),"OK\t2\t0\n")
ask(req("C"),"OK\t0\t0\n")
assert(markers[25].name=="A" and markers[60] and markers[100] and not markers[50] and not markers[40])
project=nil
ask("I","ERR\ttimeline\n")
print("TempoAxis Bridge tests passed",seq)
