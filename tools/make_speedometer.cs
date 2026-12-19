// Generates the static speedometer sprites. The analog needle and arc are drawn at runtime. Run from the repository root:
// csc /nologo /codepage:65001 /r:System.Drawing.dll /out:build\gauge.exe tools\make_speedometer.cs
// build\gauge.exe
using System;
using System.IO;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;

class Gauge {
    const int Scale = 2;
    const float X = 128, Y = 124, Start = 140, Step = 3.25f;
    const string Dir = "data/speedometer/";
    static Color C(int rgb, int a = 255) { return Color.FromArgb(a, rgb>>16, rgb>>8 & 255, rgb&255); }
    static PointF P(double deg, float r) {
        double t = deg*Math.PI/180;
        return new PointF(X+r*(float)Math.Cos(t),Y+r*(float)Math.Sin(t));
    }
    static void Sprite(string name,int w,int h,Action<Graphics> paint) {
        using(var bm = new Bitmap(w*Scale,h*Scale,PixelFormat.Format32bppArgb))
        using(var g = Graphics.FromImage(bm)) {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.ScaleTransform(Scale,Scale);
            paint(g);
            bm.Save(Dir+name+".png",ImageFormat.Png);
        }
    }
    static void Arc(Graphics g, Color color,float w,float r,float from,float sweep) {
        using(var pen = new Pen(color,w)) g.DrawArc(pen,X-r,Y-r,2*r,2*r,from,sweep);
    }
    static void Line(Graphics g,Color color,float w,PointF a,PointF b) {
        using(var pen = new Pen(color,w)) g.DrawLine(pen,a,b);
    }
    static void Text(Graphics g,string s,float x,float y,float height,Color c,float maxWidth,float slant=0,bool bold=true) {
        using(var path = new GraphicsPath())
        using(var font = new FontFamily("Bahnschrift")) {
            path.AddString(s,font,bold ? 1 : 0,100,new PointF(0,0),StringFormat.GenericTypographic);
            var b = path.GetBounds();
            float sy=height/b.Height, sx=Math.Min(sy,maxWidth/b.Width);
            using(var m = new Matrix(sx,0,-slant*sy,sy,x-(b.X+b.Width/2)*sx+slant*(b.Y+b.Height/2)*sy,y-(b.Y+b.Height/2)*sy)) path.Transform(m);
            using(var brush=new SolidBrush(c)) g.FillPath(brush,path);
        }
    }
    static void Face(Graphics g,int interval) {
        // Tinted, open-bottom glass with a feathered rim. Leave the corners transparent.
        using(var gp=new GraphicsPath()) {
            gp.AddEllipse(X-125,Y-125,250,250);
            using(var radial=new PathGradientBrush(gp)) {
                radial.CenterPoint=new PointF(X,Y);
                radial.InterpolationColors = new ColorBlend {
                    Positions=new float[]{0,.032f,.057f,.12f,.30f,.54f,1},
                    Colors=new Color[]{C(0x000408,0),C(0x02060a,54),C(0x061018,190),C(0x0b1924,230),C(0x07111b,235),C(0x050b14,226),C(0x0a1622,216)}
                };
                g.FillPath(radial,gp);
            }
        }
        Arc(g,C(0xf2fcff,108),.7f,117,Start,260);
        Arc(g,C(0x020610,210),7,111,Start,260);
        Arc(g,C(0x455c6a,218),4,111,Start,260);
        Arc(g,C(0xff5546,174),4,111,Start+208,52);
        Arc(g,C(0xe6f7ff,56),.6f,91,Start,260);
        for(int i=0;i<=80;i++) {
            float a=Start+i*Step;
            bool big=i%10==0, mid=i%5==0;
            int col=i>=64 ? 0xff705b : 0xebf8ff;
            Line(g,C(col,big?255:mid?235:158),big?2.6f:mid?1.8f:1.05f,
                 P(a,big?92:mid?96:100),P(a,105));
            if(big) {
                var pos=P(a,79);
                Text(g,(interval*i/10).ToString(),pos.X,pos.Y,10.2f,C(i>=64 ? 0xff917c:0xf1faff),23.5f,0.07f);
            }
        }
        // A small index at twelve, and two reflected highlights below the scale.
        Line(g,C(0xf4fbff,205),1.5f,P(270,116),P(270,120));
        Arc(g,C(0xd8faff,110),1,111,45,13);
        Arc(g,C(0xd8faff,110),1,111,122,13);
        Line(g,C(0xc2e4f4,100),.85f,new PointF(94,172),new PointF(162,172));
    }
    static void Main() {
        Directory.CreateDirectory(Dir);
        foreach(int n in new int[]{25,40,10}) Sprite("dial"+n,256,250,g=>Face(g,n));
        for(int n=0;n<10;n++) Sprite("d"+n,42,56,g=>Text(g,n.ToString(),21,28,50,C(0xffffff),31,.115f,true));
        Sprite("dot",12,56,g=>{using(var b=new SolidBrush(Color.White)) g.FillEllipse(b,1,44,9,9);});
        foreach(string unit in new string[]{"KMH","MPH","MPS","KMSA","MILSA","MSN"}) {
            string label=unit=="KMH"?"KM/H":unit=="KMSA"?"KM/SA":unit=="MSN"?"M/SN":unit=="MPS"?"M/S":unit=="MILSA"?"MİL/SA":"MPH";
            Sprite(unit,66,18,g=>Text(g,label,33,9,11.5f,C(0x58f4df),62,.08f));
        }
        Sprite("max",38,14,g=>Text(g,"MAX",19,7,9.5f,C(0xacbfcb),33,.09f));
    }
}
