function render(cv,key,idx){
const a=pathData[key][idx], c=cv.getContext('2d'),w=cv.width,h=cv.height;
let span=Number("@SPAN@"), scale=Math.min(w/span,h/span),dx=w/2,dy=h/2;
c.fillStyle='#102a31';c.fillRect(0,0,w,h);c.save();c.translate(dx,dy);c.scale(scale,-scale);c.lineWidth=1/scale;c.strokeStyle='#25454b';let grid=span<2?.2:5;
for(let i=-10;i<=10;i++){c.beginPath();c.moveTo(i*grid,-span);c.lineTo(i*grid,span);c.moveTo(-span,i*grid);c.lineTo(span,i*grid);c.stroke()}
c.lineCap=c.lineJoin='round';c.lineWidth=Math.min(5.7/scale,span<2?.015:.29);
for(const line of a.paths){c.strokeStyle=['#68e0c0','#ffc568','#ff846c'][line[0]];c.beginPath();c.moveTo(line[1]-100,line[2]-100);for(let j=3;j<line.length;j+=2)c.lineTo(line[j]-100,line[j+1]-100);c.stroke()}
c.restore();return a}
