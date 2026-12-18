-- TempoAxis · runs in the fuscript.exe shipped alongside Resolve.
-- Commands are data, never Lua expressions. The only transport is inherited stdio.
local prefix = "TempoAxis:section:v1:"
local resolveApp
local function hex(s)
    return (tostring(s or ""):gsub(".", function(c) return ("%02x"):format(c:byte()) end))
end
local function unhex(s)
    assert(#s % 2 == 0 and not s:find("[^0-9a-f]"),"bad hex")
    return (s:gsub("..", function(c) return string.char(tonumber(c,16)) end))
end
local function fields(line)
    local parts={}
    for token in (line.."\t"):gmatch("(.-)\t") do parts[#parts+1]=token end
    return parts
end
local function say(id,...)
    local values={...}
    for k,v in ipairs(values) do values[k]=tostring(v) end
    io.stdout:write("TA1\t",id,"\t",table.concat(values,"\t"),"\n")
    io.stdout:flush()
end
local function owns(s)
    if type(s)~="string" or s:sub(1,#prefix)~=prefix then return false end
    local h,idx=s:sub(#prefix+1):match("^([a-f0-9]+):(%d+)$")
    return h~=nil and #h==32 and tonumber(idx)>0
end
local function origin(t,start)
    -- Guess only when there is precisely one unambiguous piece of audio.
    local item
    for n=1,t:GetTrackCount("audio") do
        local list=t:GetItemListInTrack("audio",n) or {}
        if #list>1 or (item and #list>0) then return "OK",0,"-",0 end
        if list[1] then item=list[1] end
    end
    if not item then return "OK",0,"-",0 end
    local at=item:GetStart(true) - start - (item:GetLeftOffset(true) or 0)
    local mp=item:GetMediaPoolItem()
    local file=mp and mp:GetClipProperty("File Path") or ""
    return "OK",("%.9f"):format(at),hex(file),1
end
local function insert(t,args,limit)
    local hash=args[5]
    assert(#hash==32 and hash:match("^%x+$") and #args>=6 and #args<=100005,"invalid batch")
    local entries={}
    for i=6,#args do
        local frame,bar,name=args[i]:match("^(%-?%d+),(%-?%d+),([a-f0-9]+)$")
        assert(frame and #name<=4096,"invalid section")
        entries[#entries+1]={tonumber(frame),bar,unhex(name),prefix..hash..":"..(i-5)}
    end
    local map=t:GetMarkers() or {}
    local ids={}
    for pos,m in pairs(map) do if owns(m.customData) then ids[m.customData]=pos end end
    local done,same,occupied,bad,skipped=0,0,0,0,0
    for _,row in ipairs(entries) do
        local frame,bar,name,tag=unpack(row)
        if frame<0 or frame>=limit then skipped=skipped+1
        elseif ids[tag]==frame then same=same+1
        elseif ids[tag] or map[frame] then occupied=occupied+1
        elseif t:AddMarker(frame,"Cyan",name,"TempoAxis · "..bar,1,tag) then
            map[frame]={customData=tag};done=done+1
        else bad=bad+1 end
    end
    return "OK",done,same,occupied,bad,skipped
end
local function clear(t)
    local done,failed=0,0
    for _,m in pairs(t:GetMarkers() or {}) do
        if owns(m.customData) then
            if t:DeleteMarkerByCustomData(m.customData) then done=done+1 else failed=failed+1 end
        end
    end
    return "OK",done,failed
end
local function process(a)
    if not resolveApp then resolveApp=bmd.scriptapp("Resolve") end
    local r=resolveApp
    if not r then return "ERR","offline" end
    -- The Qt controller gates requests on the visible Edit view. GetCurrentPage
    -- can be unsafe while the Project Manager is rebuilding its library list.
    local pm=r:GetProjectManager()
    local p=pm and pm:GetCurrentProject()
    local t=p and p:GetCurrentTimeline()
    if not t then return "ERR","timeline" end
    local id=p:GetUniqueId().."/"..t:GetUniqueId()
    local start=t:GetStartFrame()
    local length=t:GetEndFrame()-start
    local rate=t:GetSetting("timelineFrameRate") or p:GetSetting("timelineFrameRate")
    local startTC=t:GetStartTimecode()
    local cmd=a[2]
    if cmd=="I" then
        -- Older DLLs expect exactly six fields. Only include the native
        -- timeline name when requested to check for a stale handoff.
        if a[3]=="title" then
            return "OK",id,start,length,rate,startTC,t:GetCurrentTimecode() or "-",hex(t:GetName())
        end
        return "OK",id,start,length,rate,startTC,t:GetCurrentTimecode() or "-"
    end
    if a[3]~=id or a[4]~=tostring(rate).."/"..startTC then return "ERR","changed" end
    if cmd=="O" then return origin(t,start) end
    if cmd=="J" then
        local tc=a[5]
        if not tc or not tc:match("^%d%d:%d%d:%d%d[:;]%d%d%d?$") then return "ERR","format" end
        local f=tonumber(a[6])
        if not f or f<0 or f>=length then return "ERR","range" end
        if not t:SetCurrentTimecode(tc) then return "ERR","seek" end
        return "OK",t:GetCurrentTimecode() or "-"
    end
    if cmd=="M" then return insert(t,a,length) end
    if cmd=="C" then return clear(t) end
    return "ERR","operation"
end

io.stdout:setvbuf("no")
for line in io.lines() do
    if line=="QUIT" then break end
    local args=fields(line)
    local id=args[1]
    if id and id:match("^%d+$") then
        local success,a,b,c,d,e,f,g,h=pcall(process,args)
        if success then say(id,a,b,c,d,e,f,g,h)
        else resolveApp=nil; say(id,"ERR","api",hex(a)) end
    end
end
